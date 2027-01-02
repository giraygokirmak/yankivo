#include "status_led.h"
#include "status_led_pattern.h"

#include "board.h"
#include "uart_bridge.h"
#include "wifi_mgmt.h"

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>

#define STATUS_LED_RMT_RESOLUTION_HZ 10000000U /* 0.1 us per tick */
#define STATUS_LED_TASK_PERIOD_MS 20U
#define STATUS_LED_TASK_STACK 3072U
/* One-shot green acknowledgement after a Wi-Fi connection obtains an IP. */
#define STATUS_LED_WIFI_ACK_MS 1000U

/* WS2812 timing at 10 MHz: T0H 0.3 us, T0L 0.9 us, T1H 0.9 us, T1L 0.3 us. */
#define STATUS_LED_T0H_TICKS 3U
#define STATUS_LED_T0L_TICKS 9U
#define STATUS_LED_T1H_TICKS 9U
#define STATUS_LED_T1L_TICKS 3U
#define STATUS_LED_RESET_HALF_TICKS 250U /* 25 us + 25 us = 50 us low */

#define STATUS_LED_PIN_COUNT 2U
static const gpio_num_t s_led_pins[STATUS_LED_PIN_COUNT] = {
    (gpio_num_t)YANKIVO_GPIO_LED_V11,
    (gpio_num_t)YANKIVO_GPIO_LED_V10,
};
static rmt_channel_handle_t s_channels[STATUS_LED_PIN_COUNT];
static rmt_encoder_handle_t s_encoders[STATUS_LED_PIN_COUNT];
static size_t s_channel_count;
static volatile bool s_fatal_error;
static volatile bool s_error_latched;
static volatile bool s_listening;
static volatile bool s_processing;
static volatile int64_t s_wifi_connected_until_us;
static volatile bool s_redrawn;
static status_led_rgb_t s_last_rgb;
static status_led_mode_t s_last_mode;
static TaskHandle_t s_task;

static void status_led_build_symbols(status_led_rgb_t rgb,
                                     rmt_symbol_word_t *symbols)
{
    /* WS2812 wire order is GRB, MSB first. */
    const uint8_t bytes[3] = {rgb.g, rgb.r, rgb.b};
    size_t index = 0U;
    for (size_t byte_index = 0U; byte_index < 3U; ++byte_index) {
        for (int bit = 7; bit >= 0; --bit) {
            const bool one = ((bytes[byte_index] >> bit) & 1U) != 0U;
            rmt_symbol_word_t symbol = {0};
            symbol.level0 = 1U;
            symbol.duration0 = one ? STATUS_LED_T1H_TICKS : STATUS_LED_T0H_TICKS;
            symbol.level1 = 0U;
            symbol.duration1 = one ? STATUS_LED_T1L_TICKS : STATUS_LED_T0L_TICKS;
            symbols[index++] = symbol;
        }
    }
    rmt_symbol_word_t reset = {0};
    reset.level0 = 0U;
    reset.duration0 = STATUS_LED_RESET_HALF_TICKS;
    reset.level1 = 0U;
    reset.duration1 = STATUS_LED_RESET_HALF_TICKS;
    symbols[index] = reset;
}

static void status_led_write(status_led_rgb_t rgb)
{
    if (s_channel_count == 0U) return;
    rmt_symbol_word_t symbols[25];
    status_led_build_symbols(rgb, symbols);
    const rmt_transmit_config_t tx_config = {
        .loop_count = 0,
        .flags.eot_level = 0,
    };
    for (size_t i = 0U; i < s_channel_count; ++i) {
        const esp_err_t result = rmt_transmit(s_channels[i], s_encoders[i],
                                              symbols, sizeof(symbols),
                                              &tx_config);
        if (result == ESP_OK) {
            (void)rmt_tx_wait_all_done(s_channels[i], 100);
        }
    }
}

static bool status_led_add_channel(gpio_num_t pin)
{
    rmt_channel_handle_t channel = NULL;
    rmt_encoder_handle_t encoder = NULL;
    rmt_tx_channel_config_t channel_config = {0};
    channel_config.gpio_num = pin;
    channel_config.clk_src = RMT_CLK_SRC_DEFAULT;
    channel_config.resolution_hz = STATUS_LED_RMT_RESOLUTION_HZ;
    channel_config.mem_block_symbols = 64U;
    channel_config.trans_queue_depth = 1U;
    esp_err_t result = rmt_new_tx_channel(&channel_config, &channel);
    if (result == ESP_OK) {
        rmt_copy_encoder_config_t encoder_config;
        result = rmt_new_copy_encoder(&encoder_config, &encoder);
    }
    if (result == ESP_OK) result = rmt_enable(channel);
    if (result != ESP_OK) {
        uart_bridge_logf("STATUS-LED: RMT init failed gpio=%d result=%ld",
                         (int)pin, (long)result);
        if (encoder != NULL) (void)rmt_del_encoder(encoder);
        if (channel != NULL) (void)rmt_del_channel(channel);
        return false;
    }
    s_channels[s_channel_count] = channel;
    s_encoders[s_channel_count] = encoder;
    ++s_channel_count;
    return true;
}

static bool status_led_setup(void)
{
    if (s_channel_count != 0U) return true;
    for (size_t i = 0U; i < STATUS_LED_PIN_COUNT; ++i) {
        (void)status_led_add_channel(s_led_pins[i]);
    }
    return s_channel_count != 0U;
}

static bool status_led_rgb_equal(status_led_rgb_t a, status_led_rgb_t b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static void status_led_task(void *argument)
{
    (void)argument;
    for (;;) {
        const int64_t now_us = esp_timer_get_time();
        const status_led_inputs_t inputs = {
            .fatal_error = s_fatal_error,
            .error = s_error_latched,
            .processing = s_processing,
            .listening = s_listening,
            .setup_ap = wifi_mgmt_ap_active(),
            .wifi_connecting = wifi_mgmt_sta_connecting(),
            .wifi_connected_ack = now_us < s_wifi_connected_until_us,
        };
        const uint32_t now_ms = (uint32_t)(now_us / 1000);
        const status_led_rgb_t rgb = status_led_render(&inputs, now_ms);
        const status_led_mode_t mode = status_led_select(&inputs);
        if (mode != s_last_mode) {
            uart_bridge_logf("STATUS-LED: mode=%s r=%u g=%u b=%u",
                             status_led_mode_name(mode),
                             (unsigned)rgb.r, (unsigned)rgb.g, (unsigned)rgb.b);
        }
        if (s_redrawn || !status_led_rgb_equal(rgb, s_last_rgb) ||
            mode != s_last_mode) {
            status_led_write(rgb);
            s_last_rgb = rgb;
            s_last_mode = mode;
            s_redrawn = false;
        }
        vTaskDelay(pdMS_TO_TICKS(STATUS_LED_TASK_PERIOD_MS));
    }
}

esp_err_t status_led_init(void)
{
    if (s_task != NULL) return ESP_OK;
    if (!status_led_setup()) return ESP_FAIL;
    const status_led_rgb_t off = {0U, 0U, 0U};
    status_led_write(off);
    s_last_rgb = off;
    s_last_mode = STATUS_LED_MODE_OFF;
    uart_bridge_logf("STATUS-LED: onboard RGB ready gpio=%d,%d channels=%u",
                     YANKIVO_GPIO_LED_V11, YANKIVO_GPIO_LED_V10,
                     (unsigned)s_channel_count);
    if (xTaskCreate(status_led_task, "status_led", STATUS_LED_TASK_STACK, NULL,
                    4, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void status_led_set_listening(bool listening)
{
    s_listening = listening;
    if (listening) s_processing = false;
    s_redrawn = true;
}

void status_led_set_processing(bool processing)
{
    s_processing = processing;
    if (processing) s_listening = false;
    s_redrawn = true;
}

void status_led_notify_wifi_connected(void)
{
    s_wifi_connected_until_us = esp_timer_get_time() +
                                (int64_t)STATUS_LED_WIFI_ACK_MS * 1000;
    s_redrawn = true;
}

void status_led_report_error(void)
{
    /* An error terminates the active turn indication; red is selected by
     * priority and clearing the latch later returns to idle/off. */
    s_error_latched = true;
    s_listening = false;
    s_processing = false;
    s_redrawn = true;
}

void status_led_set_fatal_error(bool active)
{
    s_fatal_error = active;
    if (active) {
        s_listening = false;
        s_processing = false;
    }
    s_redrawn = true;
}

void status_led_clear_error_events(void)
{
    s_error_latched = false;
    s_redrawn = false;
}

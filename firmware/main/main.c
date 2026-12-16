#include "app_config.h"
#include "audio.h"
#include "board.h"
#include "config_store.h"
#include "portal_server.h"
#include "turn.h"
#include "uart_bridge.h"
#include "wake.h"
#include "wifi_mgmt.h"

#include "esp_netif_sntp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ykv_app_config_t *g_config;
static volatile bool g_restart_pending;
static volatile bool g_factory_pending;

static esp_err_t publish_config(const ykv_app_config_t *candidate, char *error, size_t size,
                                uint32_t *generation)
{
    /* Portal serialization covers the NVS writer, publication and reset arm.
     * Reconfiguration is deferred during any capture/network/play turn. */
    if (g_factory_pending || !turn_prepare_reconfigure()) {
        (void)snprintf(error, size, "turn_busy");
        return ESP_ERR_INVALID_STATE;
    }
    (void)board_set_amplifier(false);
    const char *store_error = NULL;
    const ykv_config_store_status_t saved = ykv_config_store_save(candidate, generation, &store_error);
    if (saved != YKV_CONFIG_STORE_OK) {
        (void)snprintf(error, size, "%s", store_error != NULL ? store_error : "store");
        turn_cancel_reconfigure();
        return ESP_FAIL;
    }
    g_restart_pending = true;
    return ESP_OK;
}

static void turn_status(turn_state_t state, esp_err_t error)
{
    /* Only numeric category/error; the LED remains undriven until VERIFY. */
    uart_bridge_logf("Turn state: %ld (%ld)", (long)state, (long)error);
}

void app_main(void)
{
    board_init_safety();
    esp_log_set_vprintf(yankivo_uart_vprintf);
    uart_bridge_init(false);
    uart_bridge_logf("Yankivo product: UART STATUS only; H1 audio commands disabled");
    uart_bridge_logf("Trusted-LAN HTTP portal and plaintext NVS are explicitly accepted");

    esp_err_t result = audio_init();
    g_config = calloc(1U, sizeof(*g_config));
    if (g_config == NULL) result = ESP_ERR_NO_MEM;
    if (g_config != NULL) ykv_app_config_defaults(g_config);
    uint32_t generation = 0U;
    const ykv_config_store_status_t loaded = g_config != NULL
        ? ykv_config_store_load(g_config, &generation, NULL) : YKV_CONFIG_STORE_MEMORY;
    const bool complete = result == ESP_OK && loaded == YKV_CONFIG_STORE_OK &&
                          ykv_app_config_complete(g_config, NULL, 0U);
    if (loaded != YKV_CONFIG_STORE_OK && result == ESP_OK) {
        uart_bridge_logf("No committed schema-3 configuration; opening setup AP");
        ykv_app_config_defaults(g_config);
    }
    if (result == ESP_OK) result = wifi_mgmt_init(g_config);
    if (result != ESP_OK) {
        uart_bridge_logf("Audio/Wi-Fi initialization failed: %ld", (long)result);
        (void)board_set_amplifier(false);
        /* Portal is not reached if the driver/config backing is unavailable. */
        for (;;) {
            uart_bridge_poll();
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    if (!complete) wifi_mgmt_start_fallback_ap("yankivo-setup");
    const portal_callbacks_t callbacks = {
        .publish = publish_config,
        .trigger_turn = turn_request,
    };
    result = portal_server_start(g_config, &callbacks);
    if (result == ESP_OK && complete) result = turn_init(g_config);
    if (result == ESP_OK && complete) result = wake_init();
    if (result != ESP_OK) {
        uart_bridge_logf("Product startup failed: %ld", (long)result);
        (void)board_set_amplifier(false);
    }
    turn_set_status(turn_status);
    /* A discovered hostname is not a provider host/default credential. It is
     * only the SNTP server for validating public HTTPS certificates. */
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    uart_bridge_logf("Free heap: %lu; largest: %lu; config generation: %lu",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                     (unsigned long)generation);

    int64_t boot_since = 0;
    while (true) {
        uart_bridge_poll();
        wifi_mgmt_poll();
        if (complete && result == ESP_OK) {
            /* This resumes an idle listener after Wi-Fi/time acquisition. Idle
             * is idempotent, so it does not reset AFE or mutate its buffers. */
            wake_set_enabled(!turn_is_busy() && wifi_mgmt_time_synchronized());
        }
        const int64_t now = esp_timer_get_time();
        if (board_is_boot_pressed()) {
            if (boot_since == 0) boot_since = now;
            if (!g_factory_pending && now - boot_since >= 30000000) {
                g_factory_pending = true;
                wake_set_enabled(false);
                uart_bridge_logf("Factory reset armed; release BOOT to erase configuration");
            }
        } else {
            boot_since = 0;
        }
        if (g_factory_pending && !board_is_boot_pressed()) {
            (void)ykv_config_store_clear(NULL);
            (void)board_set_amplifier(false);
            esp_restart();
        }
        if (g_restart_pending) {
            /* Never reset from inside the HTTP request worker. */
            vTaskDelay(pdMS_TO_TICKS(1000));
            (void)board_set_amplifier(false);
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

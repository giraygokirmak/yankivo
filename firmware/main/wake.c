#include "wake.h"

#include "app_config.h"
#include "audio.h"
#include "turn.h"
#include "uart_bridge.h"
#include "wifi_mgmt.h"

#include "esp_afe_sr_models.h"
#include "esp_afe_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <stdlib.h>
#include <string.h>

/* No AEC/NS/VAD/AGC and no assumed 512-sample input. The only signal for a
 * product turn is WakeNet's WAKENET_DETECTED, not elapsed capture time. */
#define WAKE_MAX_FEED_SAMPLES 2048U
#define WAKE_PCM_ARENA_SAMPLES AUDIO_PRODUCT_BLOCK_SAMPLES

typedef struct {
    esp_afe_sr_data_t *data;
    int16_t feed[WAKE_MAX_FEED_SAMPLES];
    int chunk;
    int channels;
    int filled;
    bool detected;
} wake_context_t;

static const esp_afe_sr_iface_t *s_afe;
static esp_afe_sr_data_t *s_data;
static int s_chunk;
static int s_channels;
static bool s_enabled;
static volatile bool s_audio_active;
static bool s_blocked;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_idle;
static portMUX_TYPE s_state_mux = portMUX_INITIALIZER_UNLOCKED;

static bool wake_enabled(void)
{
    taskENTER_CRITICAL(&s_state_mux);
    const bool enabled = s_enabled;
    taskEXIT_CRITICAL(&s_state_mux);
    return enabled;
}

static bool wake_block(const int16_t *samples, void *opaque)
{
    wake_context_t *context = (wake_context_t *)opaque;
    if (s_blocked || !wake_enabled() || !wifi_mgmt_sta_connected()) return false;
    for (unsigned i = 0; i < WAKE_PCM_ARENA_SAMPLES; ++i) {
        if (s_blocked || !wake_enabled()) return false;
        context->feed[context->filled++] = samples[i];
        if (context->filled != context->chunk * context->channels) continue;
        /* ESP-SR returns the accepted input size, not zero on success. The
         * interface takes one configured chunk, so full size is required. */
        if (s_afe->feed(context->data, context->feed) != context->filled) {
            s_blocked = true;
            return false;
        }
        afe_fetch_result_t *result = s_afe->fetch(context->data);
        if (result != NULL && result->wakeup_state == WAKENET_DETECTED) {
            context->detected = true;
            return false;
        }
        context->filled = 0;
    }
    return true;
}

static void wake_task(void *argument)
{
    (void)argument;
    wake_context_t *context = calloc(1U, sizeof(*context));
    if (context == NULL) {
        uart_bridge_logf("Wake context allocation failed; setup portal remains available");
        s_blocked = true;
        s_audio_active = false;
        vTaskDelete(NULL);
        return;
    }
    context->data = s_data;
    context->chunk = s_chunk;
    context->channels = s_channels;
    for (;;) {
        while (!wake_enabled() || s_blocked || turn_is_busy() || !wifi_mgmt_sta_connected()) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        /* Publish ownership interest before the reset and idle semaphore. A
         * disable between those steps must not return before this task can
         * enter audio_product_capture_pcm(). */
        taskENTER_CRITICAL(&s_state_mux);
        s_audio_active = true;
        taskEXIT_CRITICAL(&s_state_mux);
        if (s_afe->reset_buffer(context->data) != 1) {
            taskENTER_CRITICAL(&s_state_mux);
            s_audio_active = false;
            taskEXIT_CRITICAL(&s_state_mux);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!wake_enabled() || turn_is_busy()) {
            taskENTER_CRITICAL(&s_state_mux);
            s_audio_active = false;
            taskEXIT_CRITICAL(&s_state_mux);
            continue;
        }
        if (s_idle == NULL || xSemaphoreTake(s_idle, portMAX_DELAY) != pdTRUE) {
            taskENTER_CRITICAL(&s_state_mux);
            s_audio_active = false;
            taskEXIT_CRITICAL(&s_state_mux);
            s_blocked = true;
            continue;
        }
        context->filled = 0;
        context->detected = false;
        size_t discarded = 0U;
        const esp_err_t result = audio_product_capture_pcm(
            (uint8_t *)context->feed, &discarded, sizeof(context->feed),
            3600000U, 0U, NULL, wake_block, NULL, context);
        taskENTER_CRITICAL(&s_state_mux);
        s_audio_active = false;
        taskEXIT_CRITICAL(&s_state_mux);
        /* A simultaneous HTTP request has already claimed TURN_CAPTURE. The
         * detected wake must not replace its error state with TURN_CAPTURE. */
        if (context->detected && result == ESP_OK && wake_enabled() &&
            wifi_mgmt_sta_connected() && !turn_is_busy()) (void)turn_request();
        xSemaphoreGive(s_idle); /* Audio mutex/arena are released before here. */
        while (!wake_enabled() || s_blocked || turn_is_busy() || !wifi_mgmt_sta_connected()) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

esp_err_t wake_init(void)
{
    if (s_task != NULL) return ESP_OK;
    srmodel_list_t *models = esp_srmodel_init("model");
    if (models == NULL) return ESP_FAIL;
    afe_config_t *configuration = afe_config_init("M", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
    if (configuration == NULL) return ESP_FAIL;
    configuration->wakenet_init = true;
    if (configuration->wakenet_model_name == NULL ||
        strcmp(configuration->wakenet_model_name, "wn9s_hiesp") != 0) {
        /* Never treat another selected/default wake word as Hi ESP. */
        afe_config_free(configuration);
        return ESP_ERR_NOT_FOUND;
    }
    configuration->aec_init = false;
    configuration->se_init = false;
    configuration->vad_init = false;
    configuration->ns_init = false;
    configuration->agc_init = false;
    configuration->afe_linear_gain = 1.0f;
    configuration->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_INTERNAL;
    s_afe = esp_afe_handle_from_config(configuration);
    if (s_afe == NULL) {
        afe_config_free(configuration);
        return ESP_FAIL;
    }
    s_data = s_afe->create_from_config(configuration);
    afe_config_free(configuration);
    if (s_data == NULL) return ESP_FAIL;
    s_chunk = s_afe->get_feed_chunksize(s_data);
    s_channels = s_afe->get_feed_channel_num(s_data);
    if (s_channels != 1 || s_chunk <= 0 || s_chunk > WAKE_MAX_FEED_SAMPLES / s_channels) {
        s_afe->destroy(s_data);
        s_data = NULL;
        return ESP_ERR_NOT_SUPPORTED;
    }
    uart_bridge_logf("WakeNet Hi ESP ready; runtime mono feed chunk=%ld samples", (long)s_chunk);
    s_idle = xSemaphoreCreateBinary();
    if (s_idle == NULL) {
        s_afe->destroy(s_data);
        s_data = NULL;
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(s_idle);
    if (xTaskCreate(wake_task, "wake", 8192, NULL, 5, &s_task) != pdPASS) {
        vSemaphoreDelete(s_idle);
        s_idle = NULL;
        s_afe->destroy(s_data);
        s_data = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void wake_set_enabled(bool enabled)
{
    taskENTER_CRITICAL(&s_state_mux);
    s_enabled = enabled;
    const TaskHandle_t wake = s_task;
    taskEXIT_CRITICAL(&s_state_mux);
    if (enabled || xTaskGetCurrentTaskHandle() == wake) return;
    /* Disable is a synchronization operation, not just a request flag. It does
     * not return while WakeNet or a pre-existing capture still owns I2S. */
    for (;;) {
        taskENTER_CRITICAL(&s_state_mux);
        const bool active = s_audio_active;
        taskEXIT_CRITICAL(&s_state_mux);
        if (!active) break;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void wake_notify_capture_complete(void)
{
    /* Compatibility entry point for diagnostics: stop listening, never trigger
     * a new turn. The next idle owner may explicitly re-enable the task. */
    wake_set_enabled(false);
}

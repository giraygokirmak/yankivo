#include "turn.h"

#include "audio.h"
#include "audio_afe.h"
#include "status_led.h"
#include "llm_client.h"
#include "llm_test_store.h"
#include "memory_plan.h"
#include "stt_budget.h"
#include "uart_bridge.h"
#include "wav.h"
#include "wifi_mgmt.h"
#include "wake.h"

#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const ykv_app_config_t *s_config;
static TaskHandle_t s_task;
static QueueHandle_t s_queue;
static turn_status_fn s_status;
static volatile turn_state_t s_state = TURN_IDLE;
static const char *s_error;
static uint8_t *s_pcm;
static size_t s_pcm_capacity;
static size_t s_budget_wav_bytes;
static portMUX_TYPE s_request_mux = portMUX_INITIALIZER_UNLOCKED;
/* Portal-owned exclusive operation (manual playback, backup/restore). While
 * held, publication of a new configuration may consume the already-claimed
 * TURN_RECONFIG state without racing another writer. */
static bool s_exclusive_held;
static volatile bool s_turn_abort;

static void publish_state(turn_state_t state, esp_err_t error)
{
    s_state = state;
    if (s_status != NULL) s_status(state, error);
}

static esp_err_t start(void *ctx)
{
    (void)ctx;
    return audio_playback_start();
}

static esp_err_t write(void *ctx, const uint8_t *data, size_t length)
{
    (void)ctx;
    return audio_playback_write(data, length);
}

static esp_err_t finish(void *ctx)
{
    (void)ctx;
    return audio_playback_finish();
}

static esp_err_t execute(void)
{
    publish_state(TURN_CAPTURE, ESP_OK);
    /* Live budget at this turn start, capped by the legacy product arena. */
    size_t budget_wav = ykv_stt_budget_wav_bytes(
        heap_caps_get_free_size(MALLOC_CAP_8BIT));
    if (budget_wav > s_pcm_capacity) budget_wav = s_pcm_capacity;
    if (budget_wav <= YKV_WAV_HEADER_BYTES) return ESP_ERR_NO_MEM;
    s_budget_wav_bytes = budget_wav;
    const size_t pcm_capacity = budget_wav - YKV_WAV_HEADER_BYTES;
    const unsigned record_ms = ykv_stt_budget_ms(budget_wav);
    size_t bytes = 0U;
    audio_afe_capture_info_t afe_info;
    esp_err_t result = audio_product_capture_afe_pcm(
        s_pcm + YKV_WAV_HEADER_BYTES, &bytes, pcm_capacity, record_ms,
        &s_turn_abort, NULL, NULL, &afe_info);
    if (s_turn_abort) return ESP_ERR_INVALID_STATE;
    if (result == ESP_OK && bytes + YKV_WAV_HEADER_BYTES > s_budget_wav_bytes) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (result != ESP_OK || bytes < 320U || bytes > UINT32_MAX - YKV_WAV_HEADER_BYTES) {
        return result == ESP_OK ? ESP_ERR_INVALID_SIZE : result;
    }
    ykv_wav_write_header(s_pcm, (uint32_t)bytes);
    publish_state(TURN_STT, ESP_OK);
    const size_t text_size = YKV_HTTP_RESPONSE_MAX + 1U;
    char *text = (char *)memory_plan_alloc(text_size, MEMORY_PLAN_PSRAM_PREFERRED);
    char *answer = (char *)memory_plan_alloc(text_size, MEMORY_PLAN_PSRAM_PREFERRED);
    if (text == NULL || answer == NULL) {
        heap_caps_free(text);
        heap_caps_free(answer);
        return ESP_ERR_NO_MEM;
    }
    result = ykv_direct_transcribe(s_config, s_pcm, bytes + YKV_WAV_HEADER_BYTES,
                                   s_budget_wav_bytes, text, text_size);
    if (s_turn_abort) result = ESP_ERR_INVALID_STATE;
    if (result == ESP_OK) {
        memset(answer, 0, text_size);
        publish_state(TURN_LLM, ESP_OK);
        /* The optional system prompt saved with the LLM test record applies
         * to every LLM request, including this product turn path. */
        ykv_llm_test_config_t *llm_record =
            (ykv_llm_test_config_t *)malloc(sizeof(*llm_record));
        const char *system_prompt = "";
        if (llm_record != NULL) {
            ykv_llm_test_defaults(llm_record);
            if (ykv_llm_test_store_load(llm_record, NULL) == YKV_LLM_TEST_STORE_OK) {
                system_prompt = ykv_llm_test_system_prompt(llm_record);
            }
        }
        result = ykv_direct_chat(s_config, system_prompt, text, answer,
                                 text_size);
        if (s_turn_abort) result = ESP_ERR_INVALID_STATE;
        if (llm_record != NULL) {
            ykv_llm_test_wipe(llm_record);
            free(llm_record);
        }
    }
    if (result == ESP_OK) {
        publish_state(TURN_TTS, ESP_OK);
        uint16_t playback_gain = YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT;
        ykv_llm_test_config_t *tts_record =
            (ykv_llm_test_config_t *)malloc(sizeof(*tts_record));
        if (tts_record != NULL) {
            ykv_llm_test_defaults(tts_record);
            if (ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, tts_record,
                                            NULL) == YKV_LLM_TEST_STORE_OK &&
                ykv_tts_test_config_valid(tts_record, true)) {
                playback_gain = tts_record->playback_gain_percent;
            }
            ykv_llm_test_wipe(tts_record);
            free(tts_record);
        }
        result = ykv_direct_speak(s_config, answer, playback_gain, start, write,
                                  finish, NULL);
        if (s_turn_abort) result = ESP_ERR_INVALID_STATE;
    }
    if (result != ESP_OK) (void)audio_playback_finish();
    memset(text, 0, text_size);
    memset(answer, 0, text_size);
    heap_caps_free(text);
    heap_caps_free(answer);
    if (result == ESP_OK) publish_state(TURN_PLAY, ESP_OK);
    return result;
}

static void task_main(void *argument)
{
    (void)argument;
    uint8_t token;
    for (;;) {
        /* The worker alone drains the accepted request. No polling path may
         * consume it between the state claim and audio acquisition. */
        if (xQueueReceive(s_queue, &token, portMAX_DELAY) != pdTRUE) continue;
        /* turn_request already excluded a competing wake detection. Disable
         * waits until any pre-existing I2S owner really releases the device. */
        wake_set_enabled(false);
        s_error = NULL;
        s_turn_abort = false;
        esp_err_t result = ESP_OK;
        if (!wifi_mgmt_time_synchronized()) {
            s_error = "time_or_wifi_not_ready";
            result = ESP_ERR_WIFI_NOT_CONNECT;
        } else {
            result = execute();
        }
        if (result == ESP_ERR_INVALID_STATE && s_turn_abort) {
            /* Preempted by an AirPlay ANNOUNCE: no error latch, just idle. */
            s_turn_abort = false;
            s_error = "cancelled";
            uart_bridge_logf("Turn cancelled by AirPlay preemption");
            publish_state(TURN_IDLE, ESP_OK);
            continue;
        }
        if (result != ESP_OK) {
            static char errors[12][24];
            static unsigned next_error;
            const unsigned slot = next_error++ % 12U;
            (void)snprintf(errors[slot], sizeof(errors[slot]), "turn_error_%d", (int)result);
            s_error = errors[slot];
            status_led_report_error();
            uart_bridge_logf("Turn failed: %s", s_error);
            publish_state(TURN_ERROR, result);
        } else {
            status_led_clear_error_events();
        }
        /* Report post-phase heap and the lifetime low-water mark. These samples
         * are not a claim that the minimum allocation within every phase was
         * measured directly. No transcript or provider response is logged. */
        uint32_t minimum = UINT32_MAX;
        for (size_t sample = 0U; sample < 64U; ++sample) {
            const uint32_t free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
            if (free < minimum) minimum = free;
            vPortYield();
        }
        if (minimum == UINT32_MAX) minimum = 0U;
        uart_bridge_logf("Post-turn heap: %lu; largest: %lu; lifetime minimum: %lu",
                         (unsigned long)minimum,
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
        publish_state(TURN_IDLE, ESP_OK);
        /* Both task context and request ownership are now idle; a subsequent
         * wake or HTTP request is a new turn, never the old one's duplicate. */
        if (wifi_mgmt_sta_connected() && wifi_mgmt_time_synchronized()) wake_set_enabled(true);
    }
}

esp_err_t turn_init(const ykv_app_config_t *config)
{
    if (config == NULL || s_task != NULL || s_config != NULL) return ESP_ERR_INVALID_ARG;
    /* A setup-only boot never enables wake or allocates a turn. Configuration
     * changes are applied by a deferred restart, not by mutating this pointer. */
    if (!ykv_app_config_complete(config, NULL, 0U)) return ESP_ERR_INVALID_STATE;
    s_config = config;
    s_queue = xQueueCreate(1U, sizeof(uint8_t));
    if (s_queue == NULL) return ESP_ERR_NO_MEM;
    s_pcm = audio_product_capture_arena();
    s_pcm_capacity = audio_product_capture_arena_size();
    if (s_pcm == NULL ||
        s_pcm_capacity < YKV_WAV_HEADER_BYTES + YKV_STT_WAV_STEP_BYTES) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        s_config = NULL;
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(task_main, "turn", 8192, NULL, 9, &s_task, 0) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        s_pcm = NULL;
        s_config = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool turn_request(void)
{
    if (s_queue == NULL || s_config == NULL || !wifi_mgmt_sta_connected() ||
        !wifi_mgmt_time_synchronized() || !ykv_app_config_complete(s_config, NULL, 0U)) return false;
    bool accepted = false;
    taskENTER_CRITICAL(&s_request_mux);
    if (s_state == TURN_IDLE && uxQueueMessagesWaiting(s_queue) == 0U) {
        /* Set the owner before asking wake to stop: no second request can pass
         * while the previous request is waiting on the audio lock. */
        s_state = TURN_CAPTURE;
        accepted = true;
        const uint8_t token = 1U;
        accepted = xQueueSend(s_queue, &token, 0) == pdTRUE;
        if (!accepted) s_state = TURN_IDLE;
    }
    taskEXIT_CRITICAL(&s_request_mux);
    if (accepted) wake_set_enabled(false);
    return accepted;
}

bool turn_prepare_reconfigure(void)
{
    if (s_queue == NULL || s_config == NULL) return true;
    bool accepted = false;
    bool claimed = false;
    taskENTER_CRITICAL(&s_request_mux);
    if (s_state == TURN_RECONFIG && s_exclusive_held) {
        /* A portal restore/backup already claimed this exclusive state. The
         * configuration save consumes the claim; a second publication before
         * the deferred restart is still rejected as busy below. */
        s_exclusive_held = false;
        accepted = true;
    } else if (s_state == TURN_IDLE && uxQueueMessagesWaiting(s_queue) == 0U) {
        s_state = TURN_RECONFIG;
        accepted = true;
        claimed = true;
    }
    taskEXIT_CRITICAL(&s_request_mux);
    if (claimed) wake_set_enabled(false);
    return accepted;
}

bool turn_exclusive_acquire(void)
{
    if (s_queue == NULL || s_config == NULL) return true;
    bool accepted = false;
    taskENTER_CRITICAL(&s_request_mux);
    if (s_state == TURN_IDLE && uxQueueMessagesWaiting(s_queue) == 0U) {
        s_state = TURN_RECONFIG;
        s_exclusive_held = true;
        accepted = true;
    }
    taskEXIT_CRITICAL(&s_request_mux);
    if (accepted) wake_set_enabled(false);
    return accepted;
}

void turn_exclusive_release(void)
{
    if (s_queue == NULL || s_config == NULL) return;
    bool released = false;
    taskENTER_CRITICAL(&s_request_mux);
    if (s_state == TURN_RECONFIG && s_exclusive_held) {
        s_state = TURN_IDLE;
        s_exclusive_held = false;
        released = true;
    }
    taskEXIT_CRITICAL(&s_request_mux);
    if (!released) return;
    publish_state(TURN_IDLE, ESP_OK);
    if (wifi_mgmt_sta_connected() && wifi_mgmt_time_synchronized()) wake_set_enabled(true);
}

void turn_cancel_reconfigure(void)
{
    bool released = false;
    taskENTER_CRITICAL(&s_request_mux);
    if (s_state == TURN_RECONFIG) {
        s_state = TURN_IDLE;
        s_exclusive_held = false;
        released = true;
    }
    taskEXIT_CRITICAL(&s_request_mux);
    if (!released) return;
    /* If saving and publication actually succeeded, the caller restarts and
     * never calls this. Only failures can return the device to WakeNet. */
    publish_state(TURN_IDLE, ESP_OK);
    if (wifi_mgmt_sta_connected() && wifi_mgmt_time_synchronized()) wake_set_enabled(true);
}

bool turn_in_progress(void)
{
    return s_state != TURN_IDLE;
}

void turn_poll(void)
{
    /* Intentionally no queue receive: the worker alone owns request lifetime. */
}

void turn_set_status(turn_status_fn callback)
{
    s_status = callback;
}

bool turn_is_busy(void)
{
    return s_state != TURN_IDLE || (s_queue != NULL && uxQueueMessagesWaiting(s_queue) != 0U);
}

void turn_cancel_active(void)
{
    s_turn_abort = true;
}

const char *turn_last_error(void)
{
    return s_error;
}

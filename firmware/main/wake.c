#include "wake.h"

#include "audio.h"
#include "audio_afe.h"
#include "portal_server.h"
#include "status_led.h"
#include "turn.h"
#include "uart_bridge.h"
#include "wifi_mgmt.h"

#include "audio_afe.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wn_iface.h"
#include "freertos/semphr.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <stdlib.h>
#include <string.h>

/* Drive the selected WakeNet10 model directly from the Voice HAT MEMS PCM
 * stream. On the original PSRAM-less ESP32 the AFE path is unusable (its ring
 * buffer needs MALLOC_CAP_SPIRAM); the ESP32-S3-DevKitC-1 N16R8 keeps the same
 * direct path so the captured PCM and wake behaviour stay bounded and tested. */
extern const uint8_t ykv_srmodels_bin_start[] __asm("_binary_srmodels_bin_start");
extern const uint8_t ykv_srmodels_bin_end[] __asm("_binary_srmodels_bin_end");

#define WAKE_MODEL_NAME "wn10_alexa"
#define WAKE_MODEL_DATA_FILE "wn10_data"
#define WAKE_MODEL_INFO_FILE "_MODEL_INFO_"
#define WAKE_MODEL_WORD_NAME "alexa"
#define WAKE_MODEL_INFO_TEXT "wakenet10_tts4h12q16p1_alexa_3_0.6_0.609"
#define WAKE_MODEL_DATA_BYTES 757312U
#define WAKE_MODEL_RATE_HZ 16000
#define WAKE_MAX_CHUNK_SAMPLES 1024U
/* DET_MODE_2CH_90 expects planar two-channel input: chunk_samples of mic0
 * followed by chunk_samples of mic1. */
#define WAKE_DET_MODE DET_MODE_2CH_90
#define WAKE_CAPTURE_DURATION_MS 3600000U
#define WAKE_RETRY_DELAY_MS 500U
#define WAKE_IDLE_POLL_MS 50U
/* WakeNet10 is an ESP-DL/flatbuffers C++ model; creating it uses markedly
 * deeper call chains than the older C WakeNet9s path. Keep headroom so the
 * model constructor never overflows the wake task stack. */
/* AFE creation + NSNet2 + WakeNet10 model handling now runs on this task;
 * keep extra stack headroom for the two prebuilt neural front ends. */
#define WAKE_TASK_STACK_BYTES 32768U
/* The wake task runs the I2S capture loop feeding the 2 s AFE ring and needs
 * to outrank Wi-Fi/lwIP and the STT uploader so a 10 ms RX block is read
 * before the 40 ms DMA cushion fills. */
#define WAKE_TASK_PRIORITY 10
/* Vendor model_create() has unchecked allocations after its outer malloc.
 * Require enough free/internal largest-block headroom before calling it so a
 * transient low-memory state skips listening instead of partially building a
 * model. On the S3 N16R8 board WakeNet10 decrypts and creates its ESP-DL model
 * (about 757 KiB of decrypted model/parameter data); after creation the
 * largest free internal block must still leave room for a manual Voice HAT
 * playback ring (96 KiB) plus portal/HTTP overhead. In current runs model
 * creation leaves ~7.79 MB free and a ~7.60 MB largest block, so wake keeps
 * listening while other listeners remain possible. */
#define WAKE_CREATE_MIN_FREE_BYTES 98304U
#define WAKE_CREATE_MIN_LARGEST_BYTES 49152U
#define WAKE_POST_CREATE_MIN_FREE_BYTES 98304U
#define WAKE_POST_CREATE_MIN_LARGEST_BYTES 32768U

_Static_assert(AUDIO_PRODUCT_BLOCK_SAMPLES > 0U, "Wake needs 10 ms PCM blocks");

typedef struct {
    model_iface_data_t *model;
    int16_t chunk[WAKE_MAX_CHUNK_SAMPLES * 2];
    int chunk_samples;
    int channel_count;
    int filled;
    bool detected;
} wake_context_t;

static const esp_wn_iface_t *s_iface;
static bool s_enabled;
static volatile bool s_audio_active;
static volatile bool s_blocked;
static TaskHandle_t s_task;
static portMUX_TYPE s_state_mux = portMUX_INITIALIZER_UNLOCKED;

static bool wake_enabled(void)
{
    taskENTER_CRITICAL(&s_state_mux);
    const bool enabled = s_enabled;
    taskEXIT_CRITICAL(&s_state_mux);
    return enabled;
}

/* Listening requires a connected STA, synchronized time, an idle product turn
 * and a portal that can accept the shared Voice HAT STT recording. */
static bool wake_ready(void)
{
    return wake_enabled() && !s_blocked && !turn_is_busy() &&
           wifi_mgmt_sta_connected() && wifi_mgmt_time_synchronized() &&
           portal_wake_allowed();
}

static bool wake_info_payload_matches(const char *data, int size)
{
    if (data == NULL || size <= 0) return false;
    const size_t expected = strlen(WAKE_MODEL_INFO_TEXT);
    if ((size_t)size < expected) return false;
    if (memcmp(data, WAKE_MODEL_INFO_TEXT, expected) != 0) return false;
    const size_t extra = (size_t)size - expected;
    if (extra == 0U) return true;
    if (extra == 1U && (data[expected] == '\n' || data[expected] == '\r')) return true;
    return extra == 2U && data[expected] == '\r' && data[expected + 1U] == '\n';
}

/* Validate the embedded srmodels image in flash before any vendor model
 * creation. The selected model is packaged by Kconfig into the application
 * image, so an unexpected or partial image must never be treated as Alexa. */
static esp_err_t wake_validate_model(srmodel_list_t *models)
{
#if !defined(CONFIG_SR_WN_WN10_ALEXA)
    (void)models;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (models == NULL || models->num <= 0 || models->model_data == NULL ||
        models->model_name == NULL) return ESP_ERR_NOT_FOUND;
    /* The two-mic AFE pipeline also requires the VADNet and NSNet2 models.
     * Validate exact names so a partial srmodels.bin can never silently
     * downgrade to WebRTC VAD or skip noise suppression. */
    if (esp_srmodel_exists(models, (char *)"vadnet1_medium") < 0 ||
        esp_srmodel_exists(models, (char *)"nsnet2") < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    int found = -1;
    for (int i = 0; i < models->num; ++i) {
        if (models->model_name[i] != NULL &&
            strcmp(models->model_name[i], WAKE_MODEL_NAME) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) return ESP_ERR_NOT_FOUND;
    if (esp_srmodel_exists(models, (char *)WAKE_MODEL_NAME) != found) {
        return ESP_ERR_NOT_FOUND;
    }
    const srmodel_data_t *model = models->model_data[found];
    if (model == NULL || model->num <= 0 || model->files == NULL ||
        model->data == NULL || model->sizes == NULL) return ESP_ERR_NOT_FOUND;
    /* WakeNet10 packages exactly two files per model: wn10_data and
     * _MODEL_INFO_ (there is no wn9_index equivalent). */
    bool data_ok = false;
    bool info_ok = false;
    unsigned matched = 0U;
    for (int i = 0; i < model->num; ++i) {
        const char *name = model->files[i];
        if (name == NULL || model->data[i] == NULL) continue;
        if (strcmp(name, WAKE_MODEL_DATA_FILE) == 0) {
            data_ok = (unsigned)model->sizes[i] == WAKE_MODEL_DATA_BYTES;
            ++matched;
        } else if (strcmp(name, WAKE_MODEL_INFO_FILE) == 0) {
            info_ok = wake_info_payload_matches(model->data[i], model->sizes[i]);
            ++matched;
        }
    }
    return matched == 2U && model->num == 2 && data_ok && info_ok
        ? ESP_OK : ESP_ERR_NOT_FOUND;
#endif
}

static bool wake_state_claim(void)
{
    taskENTER_CRITICAL(&s_state_mux);
    const bool claim = s_enabled && !s_audio_active;
    if (claim) s_audio_active = true;
    taskEXIT_CRITICAL(&s_state_mux);
    return claim;
}

static void wake_state_release(void)
{
    taskENTER_CRITICAL(&s_state_mux);
    s_audio_active = false;
    taskEXIT_CRITICAL(&s_state_mux);
}

static model_iface_data_t *wake_create_model(wake_context_t *context,
                                             esp_err_t *error_out)
{
    *error_out = ESP_OK;
    const size_t free_before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const size_t largest_before = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    uart_bridge_logf("WakeNet model create heap before: free=%lu largest=%lu",
                     (unsigned long)free_before, (unsigned long)largest_before);
    if (free_before < WAKE_CREATE_MIN_FREE_BYTES ||
        largest_before < WAKE_CREATE_MIN_LARGEST_BYTES) {
        uart_bridge_logf("WakeNet model create skipped: heap free=%lu largest=%lu; "
                         "need free>=%lu largest>=%lu",
                         (unsigned long)free_before, (unsigned long)largest_before,
                         (unsigned long)WAKE_CREATE_MIN_FREE_BYTES,
                         (unsigned long)WAKE_CREATE_MIN_LARGEST_BYTES);
        *error_out = ESP_ERR_NO_MEM;
        return NULL;
    }
    model_iface_data_t *model = s_iface->create(WAKE_MODEL_NAME, WAKE_DET_MODE);
    const size_t free_after = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const size_t largest_after = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    uart_bridge_logf("WakeNet model create heap after: free=%lu largest=%lu model=%s",
                     (unsigned long)free_after, (unsigned long)largest_after,
                     model != NULL ? "ok" : "failed");
    if (model == NULL) {
        *error_out = ESP_ERR_NO_MEM;
        return NULL;
    }
    if (free_after < WAKE_POST_CREATE_MIN_FREE_BYTES ||
        largest_after < WAKE_POST_CREATE_MIN_LARGEST_BYTES) {
        /* Keep the portal's manual playback/config paths usable: WakeNet is a
         * temporary listener, not a resident service. Destroy this model and
         * retry after a short backoff. */
        uart_bridge_logf("WakeNet model create released: post-create free=%lu "
                         "largest=%lu needs free>=%lu largest>=%lu",
                         (unsigned long)free_after, (unsigned long)largest_after,
                         (unsigned long)WAKE_POST_CREATE_MIN_FREE_BYTES,
                         (unsigned long)WAKE_POST_CREATE_MIN_LARGEST_BYTES);
        s_iface->destroy(model);
        *error_out = ESP_ERR_NO_MEM;
        return NULL;
    }
    const int chunk = s_iface->get_samp_chunksize(model);
    const int channels = s_iface->get_channel_num(model);
    const int rate = s_iface->get_samp_rate(model);
    const int words = s_iface->get_word_num(model);
    const char *word = words > 0 ? s_iface->get_word_name(model, 1) : NULL;
    if ((channels != 1 && channels != 2) || chunk <= 0 ||
        (unsigned)chunk > WAKE_MAX_CHUNK_SAMPLES ||
        rate != WAKE_MODEL_RATE_HZ || words != 1 || word == NULL ||
        strcmp(word, WAKE_MODEL_WORD_NAME) != 0) {
        uart_bridge_logf("WakeNet model metadata rejected: chunk=%d channels=%d rate=%d "
                         "words=%d word_match=%u",
                         chunk, channels, rate, words,
                         word != NULL && strcmp(word, WAKE_MODEL_WORD_NAME) == 0 ? 1U : 0U);
        s_iface->destroy(model);
        uart_bridge_logf("WakeNet model destroy heap after: free=%lu largest=%lu",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        *error_out = ESP_ERR_NOT_SUPPORTED;
        return NULL;
    }
    context->chunk_samples = chunk;
    context->channel_count = channels;
    uart_bridge_logf("WakeNet Alexa direct model ready; runtime chunk=%d samples "
                     "channels=%d det_mode=%d rate=%d; heap free=%lu largest=%lu",
                     chunk, channels, (int)WAKE_DET_MODE, rate,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    return model;
}

static void wake_destroy_model(model_iface_data_t *model, const char *reason)
{
    if (model == NULL || s_iface == NULL) return;
    uart_bridge_logf("WakeNet model destroy heap before: free=%lu largest=%lu reason=%s",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                     reason);
    s_iface->destroy(model);
    uart_bridge_logf("WakeNet model destroy heap after: free=%lu largest=%lu",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

/* Wake listening uses the direct single-slot Voice HAT microphone path
 * (36-tap FIR + 3:1 decimation), not the AFE: the AFE/NSNet2 worker adds
 * 0.3-1 s of queueing delay to wake detection, while WakeNet10 was tuned and
 * validated on this direct path. STT and product turns still use the two-mic
 * AFE + NSNet2 front end. */
static bool wake_capture_block(const int16_t *samples, void *opaque)
{
    wake_context_t *context = (wake_context_t *)opaque;
    if (context->model == NULL || s_blocked || !wake_ready()) {
        if (!s_blocked && context->model != NULL) {
            uart_bridge_logf("WAKE-CB stop: enabled=%u blocked=%u turn=%u sta=%u "
                             "time=%u allowed=%u",
                             wake_enabled() ? 1U : 0U, s_blocked ? 1U : 0U,
                             turn_is_busy() ? 1U : 0U,
                             wifi_mgmt_sta_connected() ? 1U : 0U,
                             wifi_mgmt_time_synchronized() ? 1U : 0U,
                             portal_wake_allowed() ? 1U : 0U);
        }
        return false;
    }
    const size_t count = AUDIO_PRODUCT_BLOCK_SAMPLES;
    const int channels = context->channel_count > 0 ? context->channel_count : 1;
    for (unsigned i = 0U; i < (unsigned)count; ++i) {
        if (channels == 2) {
            /* Planar layout: mic0 block then mic1 block, each chunk_samples. */
            context->chunk[context->filled] = samples[i];
            context->chunk[context->chunk_samples + context->filled] = 0;
        } else {
            context->chunk[context->filled] = samples[i];
        }
        context->filled++;
        if (context->filled != context->chunk_samples) continue;
        /* The selected WakeNet model consumes its own chunk size (for
         * example 512 samples = 32 ms at 16 kHz), while the Voice HAT
         * capture callback supplies 160-sample blocks. Accumulate across
         * block boundaries and keep the remainder for the next chunk
         * instead of assuming the sizes divide evenly. */
        const wakenet_state_t state = s_iface->detect(context->model, context->chunk);
        context->filled = 0;
        if (state == WAKENET_DETECTED || (int)state > 0) {
            context->detected = true;
            return false;
        }
    }
    return true;
}

/* Two-channel direct capture: slot 0 to planar channel 0, slot 1 to planar
 * channel 1. DET_MODE_2CH_90 lets WakeNet10 pick the better microphone per
 * frame, recovering much of the two-mic gain without the AFE CPU cost. */
static bool wake_capture_block2(const int16_t *mic0, const int16_t *mic1,
                                size_t count, void *opaque)
{
    wake_context_t *context = (wake_context_t *)opaque;
    if (context->model == NULL || s_blocked || !wake_ready()) {
        if (!s_blocked && context->model != NULL) {
            uart_bridge_logf("WAKE-CB stop: enabled=%u blocked=%u turn=%u sta=%u "
                             "time=%u allowed=%u",
                             wake_enabled() ? 1U : 0U, s_blocked ? 1U : 0U,
                             turn_is_busy() ? 1U : 0U,
                             wifi_mgmt_sta_connected() ? 1U : 0U,
                             wifi_mgmt_time_synchronized() ? 1U : 0U,
                             portal_wake_allowed() ? 1U : 0U);
        }
        return false;
    }
    if (count > AUDIO_PRODUCT_BLOCK_SAMPLES) count = AUDIO_PRODUCT_BLOCK_SAMPLES;
    for (unsigned i = 0U; i < (unsigned)count; ++i) {
        context->chunk[context->filled] = mic0[i];
        context->chunk[context->chunk_samples + context->filled] = mic1[i];
        context->filled++;
        if (context->filled != context->chunk_samples) continue;
        const wakenet_state_t state = s_iface->detect(context->model, context->chunk);
        context->filled = 0;
        if (state == WAKENET_DETECTED || (int)state > 0) {
            const int triggered = s_iface->get_triggered_channel != NULL
                ? s_iface->get_triggered_channel(context->model) : -1;
            uart_bridge_logf("WakeNet detected: state=%d triggered_channel=%d channels=%d",
                             (int)state, triggered, context->channel_count);
            context->detected = true;
            return false;
        }
    }
    return true;
}

static void wake_task(void *argument)
{
    (void)argument;
    wake_context_t *context = (wake_context_t *)calloc(1U, sizeof(*context));
    if (context == NULL) {
        uart_bridge_logf("Wake context allocation failed; setup portal remains available");
        s_blocked = true;
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        while (!wake_ready()) {
            vTaskDelay(pdMS_TO_TICKS(WAKE_IDLE_POLL_MS));
        }
        /* Publish ownership before model creation. A concurrent disable that
         * observes s_enabled=false either prevents this claim or sees
         * s_audio_active and waits until the model and audio are released. */
        if (!wake_state_claim()) {
            vTaskDelay(pdMS_TO_TICKS(WAKE_IDLE_POLL_MS));
            continue;
        }
        if (!wake_ready()) {
            wake_state_release();
            continue;
        }
        /* Reset per-attempt detection state before creation so a failed
         * creation can never reuse a previous session's detection. */
        context->model = NULL;
        context->filled = 0;
        context->detected = false;
        esp_err_t create_error = ESP_OK;
        model_iface_data_t *model = wake_create_model(context, &create_error);
        if (model != NULL) {
            context->model = model;
            context->filled = 0;
            if (wake_ready()) {
                size_t discarded = 0U;
                esp_err_t result;
                if (context->channel_count == 2) {
                    /* Both microphone slots, planar two-channel WakeNet10. */
                    result = audio_product_capture_pcm_2slot(
                        (uint8_t *)context->chunk, &discarded, sizeof(context->chunk),
                        WAKE_CAPTURE_DURATION_MS, NULL, wake_capture_block2, context);
                } else {
                    /* Fallback: direct slot-0 microphone capture. */
                    result = audio_product_capture_pcm(
                        (uint8_t *)context->chunk, &discarded, sizeof(context->chunk),
                        WAKE_CAPTURE_DURATION_MS, 0U, NULL, wake_capture_block, NULL,
                        context);
                }
                if (context->detected && result != ESP_OK) {
                    uart_bridge_logf("WakeNet detection capture ended with error=%ld",
                                     (long)result);
                }
            }
            /* Release the model synchronously before clearing audio ownership
             * and before starting the STT recording chain. The vendor clean
             * routine is intentionally never called. */
            wake_destroy_model(model, context->detected ? "detected" : "disable/idle");
            context->model = NULL;
        } else {
            uart_bridge_logf("WakeNet model creation failed error=%ld; listening retry",
                             (long)create_error);
            if (create_error == ESP_ERR_NOT_SUPPORTED) s_blocked = true;
        }
        const bool detected = context->detected;
        wake_state_release();
        if (detected && !s_blocked) {
            /* On detection start the same portal Voice HAT STT recording flow
             * as the STT panel button. The portal start is atomic and
             * re-checks every busy/exclusive/configuration gate, so a lost
             * race is simply ignored and the listener can resume. */
            if (wake_ready()) {
                status_led_notify_wake_detected();
                uart_bridge_logf("WakeNet Alexa detected; heap free=%lu largest=%lu",
                                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                                 (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
                if (!portal_wake_record_start()) {
                    uart_bridge_logf("WakeNet recording start refused; heap free=%lu largest=%lu",
                                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
                }
            } else {
                uart_bridge_logf("WakeNet detection discarded: state became busy before start");
            }
        }
        if (create_error == ESP_ERR_NO_MEM) {
            vTaskDelay(pdMS_TO_TICKS(WAKE_RETRY_DELAY_MS));
        }
    }
}

esp_err_t wake_init(void)
{
    if (s_task != NULL) return ESP_OK;
    const size_t embedded_bytes =
        (size_t)(ykv_srmodels_bin_end - ykv_srmodels_bin_start);
    if (embedded_bytes == 0U) return ESP_ERR_NOT_FOUND;
    srmodel_list_t *models = srmodel_load(ykv_srmodels_bin_start);
    if (models == NULL) return ESP_ERR_NOT_FOUND;
    const esp_err_t validation = wake_validate_model(models);
    if (validation != ESP_OK) return validation;
    const esp_wn_iface_t *iface = esp_wn_handle_from_name(WAKE_MODEL_NAME);
    if (iface == NULL || iface->create == NULL || iface->destroy == NULL ||
        iface->detect == NULL || iface->get_samp_chunksize == NULL ||
        iface->get_channel_num == NULL || iface->get_samp_rate == NULL ||
        iface->get_word_num == NULL || iface->get_word_name == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    s_iface = iface;
    ykv_afe_set_models(models);
    uart_bridge_logf("WakeNet Alexa + vadnet1_medium + nsnet2 models validated in "
                     "embedded srmodels (two-mic AFE MMNR path); bytes=%lu heap free=%lu "
                     "largest=%lu",
                     (unsigned long)embedded_bytes,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    /* Wake/airplay runtime keeps internal RAM for Wi-Fi/lwIP and the
     * model allocations; put the 32 KB wake task stack in PSRAM like the
     * AirPlay-time wake task. */
    if (xTaskCreatePinnedToCoreWithCaps(wake_task, "wake", WAKE_TASK_STACK_BYTES,
                                        NULL, WAKE_TASK_PRIORITY, &s_task, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_iface = NULL;
        s_task = NULL;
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
    /* Disable is a synchronization operation, not just a request flag. It
     * does not return while the wake task still owns the model or a
     * pre-existing capture still owns I2S. */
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

/* ---- AirPlay full-duplex wake capture ---------------------------------- */
typedef struct {
    model_iface_data_t *model;
    int chunk_samples;
    int16_t chunk[WAKE_MAX_CHUNK_SAMPLES];
    int filled;
    volatile bool detected;
    volatile bool stop;
    SemaphoreHandle_t done;
    ykv_afe_session_t *afe;
} cast_wake_ctx_t;

static cast_wake_ctx_t *s_cast_wake;
static TaskHandle_t s_cast_wake_task;
static volatile bool s_cast_wake_detected;

static bool cast_wake_block(const int16_t *samples, size_t count,
                            const ykv_afe_frame_info_t *info, void *ctx)
{
    (void)info;
    cast_wake_ctx_t *w = (cast_wake_ctx_t *)ctx;
    if (w == NULL || w->model == NULL || w->stop) return false;
    for (size_t i = 0U; i < count; ++i) {
        w->chunk[w->filled++] = samples[i];
        if (w->filled != w->chunk_samples) continue;
        const wakenet_state_t state = s_iface->detect(w->model, w->chunk);
        w->filled = 0;
        if (state == WAKENET_DETECTED || (int)state > 0) {
            w->detected = true;
            s_cast_wake_detected = true;
            uart_bridge_logf("AIRPLAY-WAKE: detected state=%d", (int)state);
            return false;
        }
    }
    return true;
}

static void cast_wake_task(void *argument)
{
    cast_wake_ctx_t *w = (cast_wake_ctx_t *)argument;
    const char *error = NULL;
    if (s_iface == NULL) {
        w->stop = true;
    } else {
        model_iface_data_t *model = s_iface->create(WAKE_MODEL_NAME, DET_MODE_90);
        if (model == NULL) {
            uart_bridge_logf("AIRPLAY-WAKE: model create failed");
        } else {
            const int chunk = s_iface->get_samp_chunksize(model);
            const int channels = s_iface->get_channel_num(model);
            if (channels != 1 || chunk <= 0 || chunk > WAKE_MAX_CHUNK_SAMPLES) {
                s_iface->destroy(model);
                model = NULL;
                uart_bridge_logf("AIRPLAY-WAKE: model metadata rejected channels=%d chunk=%d",
                                 channels, chunk);
            } else {
                w->chunk_samples = chunk;
                w->model = model;
            }
        }
        if (w->model != NULL && ykv_afe_session_open(&w->afe, &error) == ESP_OK) {
            int16_t mic0[AUDIO_PRODUCT_BLOCK_SAMPLES];
            int16_t mic1[AUDIO_PRODUCT_BLOCK_SAMPLES];
            int16_t ref[AUDIO_PRODUCT_BLOCK_SAMPLES];
            const int64_t started = esp_timer_get_time();
            while (!w->stop && !w->detected) {
                if (audio_airplay_read_block(mic0, mic1, ref) != ESP_OK) {
                    vTaskDelay(pdMS_TO_TICKS(5));
                    continue;
                }
                bool stopped = false;
                (void)ykv_afe_session_feed(w->afe, mic0, mic1, ref,
                                           AUDIO_PRODUCT_BLOCK_SAMPLES,
                                           cast_wake_block, w, &stopped);
                if (stopped || ykv_afe_session_stopped(w->afe)) break;
            }
            uart_bridge_logf("AIRPLAY-WAKE: capture end ms=%u detected=%u",
                             (unsigned)((esp_timer_get_time() - started) / 1000),
                             w->detected ? 1U : 0U);
            ykv_afe_session_close(w->afe);
            w->afe = NULL;
            s_iface->destroy(w->model);
            w->model = NULL;
        } else if (w->model != NULL) {
            uart_bridge_logf("AIRPLAY-WAKE: AFE open failed %s",
                             error != NULL ? error : "unknown");
            s_iface->destroy(w->model);
            w->model = NULL;
        }
    }
    xSemaphoreGive(w->done);
    vTaskDeleteWithCaps(NULL);
}

bool wake_airplay_start(void)
{
    if (s_cast_wake != NULL || s_iface == NULL) return false;
    cast_wake_ctx_t *w = (cast_wake_ctx_t *)calloc(1U, sizeof(*w));
    if (w == NULL) {
        uart_bridge_logf("AIRPLAY-WAKE: context alloc failed");
        return false;
    }
    w->done = xSemaphoreCreateBinary();
    if (w->done == NULL) {
        free(w);
        return false;
    }
    s_cast_wake_detected = false;
    s_cast_wake = w;
    /* The AirPlay session leaves only a few KiB of internal heap free; the
     * AirPlay wake task's stack therefore comes from PSRAM. */
    if (xTaskCreatePinnedToCoreWithCaps(cast_wake_task, "airplay_wake", 16384U,
                                        w, 8, &s_cast_wake_task, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(w->done);
        free(w);
        s_cast_wake = NULL;
        s_cast_wake_task = NULL;
        uart_bridge_logf("AIRPLAY-WAKE: task create failed free=%lu largest=%lu int_free=%lu int_largest=%lu",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        return false;
    }
    return true;
}

void wake_airplay_stop(void)
{
    cast_wake_ctx_t *w = s_cast_wake;
    if (w == NULL) return;
    w->stop = true;
    (void)xSemaphoreTake(w->done, pdMS_TO_TICKS(5000));
    s_cast_wake = NULL;
    s_cast_wake_task = NULL;
    vSemaphoreDelete(w->done);
    free(w);
}

bool wake_airplay_take_detected(void)
{
    const bool detected = s_cast_wake_detected;
    s_cast_wake_detected = false;
    return detected;
}

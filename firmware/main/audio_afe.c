#include "audio_afe.h"

#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_nsn_iface.h"
#include "esp_nsn_models.h"
#include "esp_timer.h"
#include "uart_bridge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdlib.h>
#include <string.h>

#define AFE_TAG "YKV-AFE"
#define AFE_NS_MODEL_NAME "nsnet2"
#define AFE_VAD_MODEL_NAME "vadnet1_medium"
#define AFE_BLOCK_SAMPLES 160U
#define AFE_MAX_FEED_CHUNK 1024
#define AFE_MAX_FETCH_CHUNK 1024
/* Input decoupling ring: 1 second of 16 kHz MMNR frames in PSRAM. The
 * capture task only reads I2S and pushes here; a separate AFE worker feeds
 * the AFE and runs NSNet2 (when enabled) so a slow block never overflows RX
 * DMA. Kept at 1 s so a transient worker stall cannot add multi-second wake
 * latency; ring_peak_ms telemetry reports the worst backlog. */
#define AFE_RING_FRAMES (YKV_AFE_SAMPLE_RATE * 1U)
#define AFE_WORKER_STACK 16384U
/* Above the AFE internal processing task (5) and below STT uploader (7) and
 * capture (9) so the worker can always feed and drain the AFE ring; the 1 s
 * input ring absorbs capture scheduling jitter. */
#define AFE_WORKER_PRIORITY 6

/* The prebuilt 2-mic AFE creates its processing task with an internal stack.
 * Keep the feed/fetch state in PSRAM where possible and never copy audio into
 * the tiny HTTP/portal stacks. */
struct ykv_afe_session {
    const esp_afe_sr_iface_t *iface;
    esp_afe_sr_data_t *afe;
    const esp_nsn_iface_t *ns_iface;
    esp_nsn_data_t *ns;
    int feed_chunk;
    int fetch_chunk;
    int feed_channels;
    int16_t *feed;          /* feed_chunk * feed_channels */
    int16_t *ns_in;         /* ns_chunk */
    int16_t *ns_out;        /* ns_chunk */
    int16_t *pending;       /* NSNet2 output FIFO, 10 ms block emitter */
    size_t pending_capacity;
    size_t pending_length;
    int feed_fill;          /* interleaved input frames accumulated */
    int ns_fill;            /* enhanced mono samples accumulated */
    unsigned fetched_frames;/* fetch_chunk frames successfully consumed */
    unsigned fed_frames;
    unsigned fetched_samples;
    unsigned emitted_blocks;
    unsigned vad_speech_blocks;
    unsigned feed_max_us;
    unsigned feed_total_us;
    unsigned feed_calls;
    unsigned fetch_max_us;
    unsigned ns_max_us;
    unsigned ns_total_us;
    unsigned ns_calls;
    unsigned ns_hangover;
    unsigned ring_peak_frames;
    unsigned worker_chunks;
    /* Input decoupling ring (4 interleaved channels, same MMNR order). */
    int16_t *ring;
    size_t ring_head;
    size_t ring_tail;
    size_t ring_used;
    SemaphoreHandle_t ring_lock;
    SemaphoreHandle_t worker_done;
    TaskHandle_t worker;
    ykv_afe_block_fn worker_callback;
    void *worker_ctx;
    volatile bool worker_stop;
    volatile bool worker_stopped;
    volatile bool worker_running;
    unsigned dropped_input_frames;
};

static srmodel_list_t *s_models;

static void afe_worker_task(void *argument);
static void ykv_afe_session_flush(ykv_afe_session_t *session,
                                  ykv_afe_block_fn callback, void *ctx);

static void *afe_calloc_prefer_internal(size_t count, size_t size)
{
    void *memory = heap_caps_calloc(count, size,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_calloc(count, size,
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return memory;
}

void ykv_afe_set_models(srmodel_list_t *models)
{
    s_models = models;
}

static bool afe_logged_pipeline;

static void afe_config_log(const afe_config_t *config)
{
    uart_bridge_logf("AFE config: aec=%u/%d se=%u ns=%u/%s vad=%u/%s agc=%u/%d "
                     "type=%d mode=%d pcm=%d mic=%d ref=%d",
                     config->aec_init ? 1U : 0U, (int)config->aec_mode,
                     config->se_init ? 1U : 0U,
                     config->ns_init ? 1U : 0U,
                     config->ns_model_name != NULL ? config->ns_model_name : "none",
                     config->vad_init ? 1U : 0U,
                     config->vad_model_name != NULL ? config->vad_model_name : "none",
                     config->agc_init ? 1U : 0U, (int)config->agc_mode,
                     (int)config->afe_type, (int)config->afe_mode,
                     config->pcm_config.total_ch_num, config->pcm_config.mic_num,
                     config->pcm_config.ref_num);
}

esp_err_t ykv_afe_session_open(ykv_afe_session_t **out, const char **error)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    *out = NULL;
    if (error != NULL) *error = "invalid_argument";
    if (s_models == NULL) {
        if (error != NULL) *error = "models_unavailable";
        return ESP_ERR_INVALID_STATE;
    }
    const size_t free_before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const size_t largest_before = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    afe_config_t *config = afe_config_init(YKV_AFE_INPUT_FORMAT, s_models,
                                           AFE_TYPE_SR, AFE_MODE_HIGH_PERF);
    if (config == NULL) {
        if (error != NULL) *error = "afe_config";
        return ESP_ERR_NO_MEM;
    }
    /* afe_config_init enables AEC/SE only for the default policy. Explicitly
     * request the complete front end from the product policy. The vendor
     * two-mic SE path cannot run AFE-internal NS simultaneously (config_check
     * clears ns_init when se_init is set), so NSNet2 runs on the AFE output
     * before STT/WakeNet; the AFE's own NS remains disabled and is logged. */
    config->aec_init = true;
    /* Keep the high-performance AEC and two-mic SE path: low-cost AEC/AFE
     * modes degraded the BSS output enough that WakeNet10 stopped detecting
     * ("Alexa" ignored). The heavy DSP now runs on the decoupled afe_work
     * task and NSNet2 is bypassed in quiet frames so the 64 ms budget fits. */
    config->aec_mode = AEC_MODE_SR_HIGH_PERF;
    config->aec_filter_length = 4;
    config->aec_nlp_level = AEC_NLP_LEVEL_AGGR;
    config->se_init = true;
    config->ns_init = false;
    config->ns_model_name = NULL;
    config->vad_init = true;
    config->vad_model_name = (char *)AFE_VAD_MODEL_NAME;
    config->vad_min_speech_ms = 128;
    config->vad_min_noise_ms = 1000;
    config->vad_delay_ms = 128;
    config->vad_mute_playback = false;
    config->vad_enable_channel_trigger = false;
    config->vad_energy_threshold = AFE_VAD_ENERGY_THRESHOLD_DEFAULT;
    config->wakenet_init = false;
    config->wakenet_model_name = NULL;
    config->wakenet_model_name_2 = NULL;
    config->agc_init = true;
    config->agc_mode = AFE_AGC_MODE_WEBRTC;
    config->agc_compression_gain_db = 9;
    config->agc_target_level_dbfs = 3;
    config->afe_type = AFE_TYPE_SR;
    config->afe_mode = AFE_MODE_HIGH_PERF;
    /* The AFE internal processing task (AEC/BSS/VAD/AGC) runs on core 1,
     * beside the afe_work task (feed/fetch + NSNet2) at priority 6. */
    config->afe_perferred_core = 1;
    config->afe_perferred_priority = 5;
    config->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    config->fixed_first_channel = false;
    config->fixed_output_channel = false;
    config->output_playback_channel = false;
    config->afe_linear_gain = 1.0f;
    afe_config_t *checked = afe_config_check(config);
    if (checked != NULL) config = checked;
    afe_config_log(config);

    const esp_afe_sr_iface_t *iface = esp_afe_handle_from_config(config);
    if (iface == NULL || iface->create_from_config == NULL ||
        iface->feed == NULL || iface->fetch_with_delay == NULL ||
        iface->get_feed_chunksize == NULL || iface->get_fetch_chunksize == NULL ||
        iface->get_feed_channel_num == NULL || iface->destroy == NULL ||
        iface->print_pipeline == NULL) {
        afe_config_free(config);
        if (error != NULL) *error = "afe_interface";
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_afe_sr_data_t *afe = iface->create_from_config(config);
    if (afe == NULL) {
        afe_config_free(config);
        if (error != NULL) *error = "afe_create";
        return ESP_ERR_NO_MEM;
    }
    const int feed_chunk = iface->get_feed_chunksize(afe);
    const int fetch_chunk = iface->get_fetch_chunksize(afe);
    const int feed_channels = iface->get_feed_channel_num(afe);
    const int sample_rate = iface->get_samp_rate(afe);
    if (feed_chunk <= 0 || feed_chunk > AFE_MAX_FEED_CHUNK ||
        fetch_chunk <= 0 || fetch_chunk > AFE_MAX_FETCH_CHUNK ||
        feed_channels != (int)YKV_AFE_INPUT_CHANNELS ||
        sample_rate != YKV_AFE_SAMPLE_RATE) {
        uart_bridge_logf("AFE metadata rejected: feed_chunk=%d fetch_chunk=%d "
                         "channels=%d rate=%d", feed_chunk, fetch_chunk,
                         feed_channels, sample_rate);
        iface->destroy(afe);
        afe_config_free(config);
        if (error != NULL) *error = "afe_metadata";
        return ESP_ERR_NOT_SUPPORTED;
    }
    afe_config_free(config);

    /* The non-blocking fetch path intentionally queries the AFE ring before
     * a fetch frame is ready; suppress the vendor empty-ring warning rather
     * than flooding the serial log every 64 ms feed. */
    esp_log_level_set("AFE", ESP_LOG_ERROR);
    ykv_afe_session_t *session =
        (ykv_afe_session_t *)heap_caps_calloc(1, sizeof(*session),
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (session == NULL) {
        session = (ykv_afe_session_t *)heap_caps_calloc(
            1, sizeof(*session), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    /* The feed/fetch buffers are small and the AFE already owns ~1.2 MB of
     * PSRAM; keep the session struct internal (hot) and buffers in internal
     * RAM where possible. The AFE processing task runs at the configured
     * core/priority. */
    if (session == NULL) {
        iface->destroy(afe);
        if (error != NULL) *error = "session_memory";
        return ESP_ERR_NO_MEM;
    }
    session->iface = iface;
    session->afe = afe;
    session->feed_chunk = feed_chunk;
    session->fetch_chunk = fetch_chunk;
    session->feed_channels = feed_channels;
    const size_t feed_bytes = (size_t)feed_chunk * (size_t)feed_channels *
                              sizeof(int16_t);
    session->feed = (int16_t *)heap_caps_calloc(1, feed_bytes,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (session->feed == NULL) {
        session->feed = (int16_t *)afe_calloc_prefer_internal(1, feed_bytes);
    }
    session->ring = (int16_t *)heap_caps_calloc(
        AFE_RING_FRAMES * YKV_AFE_INPUT_CHANNELS, sizeof(int16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    session->ring_lock = xSemaphoreCreateMutex();
    session->worker_done = xSemaphoreCreateBinary();
    session->worker_callback = NULL;
    session->worker_ctx = NULL;
    if (session->feed == NULL || session->ring == NULL ||
        session->ring_lock == NULL || session->worker_done == NULL) {
        ykv_afe_session_close(session);
        if (error != NULL) *error = "afe_buffers";
        return ESP_ERR_NO_MEM;
    }

    /* NSNet2 is the external NS stage. It runs after AEC+SE+VAD+AGC and
     * before WakeNet/STT, which avoids the vendor two-mic SE/NS conflict.
     * The AFE's own internal NS is explicitly disabled and logged above. */
    const char *ns_error = NULL;
    /* The model name passed to the interface must match the loaded srmodel
     * directory name ("nsnet2"). */
    (void)AFE_NS_MODEL_NAME;
    const esp_nsn_iface_t *ns_iface = esp_nsnet_handle_from_name((char *)AFE_NS_MODEL_NAME);
    if (ns_iface == NULL || ns_iface->create == NULL ||
        ns_iface->get_samp_chunksize == NULL || ns_iface->process == NULL ||
        ns_iface->destroy == NULL) {
        ns_error = "nsnet_interface";
    } else {
        session->ns_iface = ns_iface;
        session->ns = ns_iface->create((char *)AFE_NS_MODEL_NAME);
        if (session->ns == NULL) {
            ns_error = "nsnet_create";
        } else {
            const int ns_chunk = ns_iface->get_samp_chunksize(session->ns);
            const int ns_rate = ns_iface->get_samp_rate != NULL
                ? ns_iface->get_samp_rate(session->ns) : -1;
            if (ns_chunk <= 0 || ns_chunk > (AFE_MAX_FETCH_CHUNK * 2) ||
                ns_rate != YKV_AFE_SAMPLE_RATE) {
                ns_error = "nsnet_metadata";
            } else {
                session->ns_in = (int16_t *)afe_calloc_prefer_internal(
                    1, (size_t)ns_chunk * sizeof(int16_t));
                session->ns_out = (int16_t *)afe_calloc_prefer_internal(
                    1, (size_t)ns_chunk * sizeof(int16_t));
                session->pending_capacity = (size_t)ns_chunk + AFE_BLOCK_SAMPLES;
                session->pending = (int16_t *)afe_calloc_prefer_internal(
                    1, session->pending_capacity * sizeof(int16_t));
                if (session->ns_in == NULL || session->ns_out == NULL ||
                    session->pending == NULL) {
                    ns_error = "nsnet_buffers";
                } else {
                    session->ns_fill = 0;
                    session->pending_length = 0U;
                    uart_bridge_logf("AFE NS ready model=%s chunk=%d rate=%d",
                                     AFE_NS_MODEL_NAME, ns_chunk, ns_rate);
                }
            }
        }
    }
    if (ns_error != NULL) {
        uart_bridge_logf("AFE NS unavailable error=%s", ns_error);
        ykv_afe_session_close(session);
        if (error != NULL) *error = ns_error;
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (!afe_logged_pipeline) {
        afe_logged_pipeline = true;
        iface->print_pipeline(afe);
    }
    const size_t internal_free_before_worker =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t internal_largest_before_worker =
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    /* afe_work runs on core 1 above the AFE internal task (5) so feed and
     * fetch keep pace with the 64 ms input chunk. */
    const BaseType_t worker_created = xTaskCreatePinnedToCoreWithCaps(
        afe_worker_task, "afe_work", AFE_WORKER_STACK, session,
        AFE_WORKER_PRIORITY, &session->worker, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (worker_created != pdPASS) {
        uart_bridge_logf("AFE worker create failed: stack=%u internal_free=%lu "
                         "internal_largest=%lu",
                         (unsigned)AFE_WORKER_STACK,
                         (unsigned long)internal_free_before_worker,
                         (unsigned long)internal_largest_before_worker);
        session->worker = NULL;
        ykv_afe_session_close(session);
        if (error != NULL) *error = "afe_worker";
        return ESP_ERR_NO_MEM;
    }
    uart_bridge_logf("AFE session ready: feed_chunk=%d fetch_chunk=%d channels=%d "
                     "heap_before free=%lu largest=%lu heap_after free=%lu largest=%lu",
                     feed_chunk, fetch_chunk, feed_channels,
                     (unsigned long)free_before, (unsigned long)largest_before,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    *out = session;
    if (error != NULL) *error = NULL;
    return ESP_OK;
}

void ykv_afe_session_close(ykv_afe_session_t *session)
{
    if (session == NULL) return;
    if (session->worker != NULL && !session->worker_stopped &&
        session->worker_done != NULL) {
        session->worker_stop = true;
        (void)xSemaphoreTake(session->worker_done, pdMS_TO_TICKS(3000));
    }
    if (session->ns != NULL && session->ns_iface != NULL &&
        session->ns_iface->destroy != NULL) {
        session->ns_iface->destroy(session->ns);
    }
    if (session->afe != NULL && session->iface != NULL &&
        session->iface->destroy != NULL) {
        session->iface->destroy(session->afe);
    }
    if (session->ring_lock != NULL) vSemaphoreDelete(session->ring_lock);
    if (session->worker_done != NULL) vSemaphoreDelete(session->worker_done);
    free(session->feed);
    free(session->ring);
    free(session->ns_in);
    free(session->ns_out);
    free(session->pending);
    memset(session, 0, sizeof(*session));
    free(session);
}

static bool afe_emit_block(ykv_afe_session_t *session,
                           const int16_t *samples, size_t count,
                           const ykv_afe_frame_info_t *info,
                           ykv_afe_block_fn callback, void *ctx)
{
    session->emitted_blocks++;
    if (info != NULL && info->speech) session->vad_speech_blocks++;
    return callback == NULL ? true : callback(samples, count, info, ctx);
}

/* Process one NSNet2 frame worth of AFE enhanced mono samples and emit
 * complete 160-sample (10 ms) blocks. The 512-sample NSNet2 frame leaves a
 * 32-sample remainder that must survive to the next frame; the pending FIFO
 * preserves it instead of dropping audio. */
/* NSNet2 costs ~12 ms per 32 ms frame (~37% of a core). During sleep/quiet
 * periods WakeNet still needs a continuous stream, but running NSNet2 there
 * starves the I2S capture loop and the TTS TX pacer. Bypass it while the
 * frame is quiet and VADNet reports no speech; resume one frame after energy
 * crosses the threshold and keep it active for ~1 s of hangover. */
#define AFE_NS_BYPASS_PEAK 300
#define AFE_NS_HANGOVER_FRAMES 31U

static bool afe_process_ns_frame(ykv_afe_session_t *session,
                                 const int16_t *frame,
                                 const ykv_afe_frame_info_t *info,
                                 ykv_afe_block_fn callback, void *ctx)
{
    const int ns_chunk = session->ns_iface->get_samp_chunksize(session->ns);
    int peak = 0;
    for (int i = 0; i < ns_chunk; ++i) {
        const int sample = frame[i];
        const int absolute = sample < 0 ? -sample : sample;
        if (absolute > peak) peak = absolute;
    }
    if ((info != NULL && info->speech) || peak >= AFE_NS_BYPASS_PEAK) {
        session->ns_hangover = AFE_NS_HANGOVER_FRAMES;
    } else if (session->ns_hangover > 0U) {
        session->ns_hangover--;
    }
    if (session->ns_hangover == 0U) {
        memcpy(session->ns_out, frame, (size_t)ns_chunk * sizeof(int16_t));
    } else {
        const int64_t ns_started = esp_timer_get_time();
        session->ns_iface->process(session->ns, (int16_t *)frame,
                                   session->ns_out);
        const int64_t ns_done = esp_timer_get_time();
        if (ns_done >= ns_started) {
            const unsigned elapsed = (unsigned)(ns_done - ns_started);
            if (elapsed > session->ns_max_us) session->ns_max_us = elapsed;
            session->ns_total_us += elapsed;
        }
        session->ns_calls++;
    }
    if (session->pending_length + (size_t)ns_chunk > session->pending_capacity) {
        return false;
    }
    memcpy(session->pending + session->pending_length, session->ns_out,
           (size_t)ns_chunk * sizeof(int16_t));
    session->pending_length += (size_t)ns_chunk;
    size_t consumed = 0U;
    bool keep_going = true;
    while (session->pending_length - consumed >= AFE_BLOCK_SAMPLES) {
        ykv_afe_frame_info_t block_info = *info;
        if (!afe_emit_block(session, session->pending + consumed,
                            AFE_BLOCK_SAMPLES, &block_info, callback, ctx)) {
            consumed += AFE_BLOCK_SAMPLES;
            keep_going = false;
            break;
        }
        consumed += AFE_BLOCK_SAMPLES;
    }
    if (consumed != 0U) {
        session->pending_length -= consumed;
        if (session->pending_length != 0U) {
            memmove(session->pending, session->pending + consumed,
                    session->pending_length * sizeof(int16_t));
        }
    }
    return keep_going;
}

static bool afe_consume_fetch(ykv_afe_session_t *session,
                              afe_fetch_result_t *result,
                              ykv_afe_block_fn callback, void *ctx);

/* Fetch exactly the frames implied by the samples already fed. */
static bool afe_pump_fetch(ykv_afe_session_t *session,
                           ykv_afe_block_fn callback, void *ctx,
                           TickType_t wait_ticks)
{
    const unsigned target = session->fed_frames / (unsigned)session->fetch_chunk;
    while (session->fetched_frames < target) {
        afe_fetch_result_t *result =
            session->iface->fetch_with_delay(session->afe, wait_ticks);
        /* ESP_FAIL (-1) means the internal ring did not yet hold a complete
         * fetch frame; it is not a fatal AFE error. */
        if (result == NULL || result->ret_value == ESP_FAIL) break;
        ++session->fetched_frames;
        if (!afe_consume_fetch(session, result, callback, ctx)) return false;
    }
    return true;
}

/* Feed one accumulated MMNR chunk to AFE and drain ready output. Runs on the
 * AFE worker task, never on the I2S capture task. */
static bool afe_feed_chunk_from_ring(ykv_afe_session_t *session,
                                     ykv_afe_block_fn callback, void *ctx)
{
    session->fed_frames += (unsigned)session->feed_chunk;
    const int64_t feed_started = esp_timer_get_time();
    const int fed = session->iface->feed(session->afe, session->feed);
    const int64_t feed_done = esp_timer_get_time();
    if (fed < 0) return false;
    if (feed_done >= feed_started) {
        const unsigned elapsed = (unsigned)(feed_done - feed_started);
        if (elapsed > session->feed_max_us) session->feed_max_us = elapsed;
        session->feed_total_us += elapsed;
    }
    session->feed_calls++;
    /* Non-blocking fetch: wait_ticks=20 made the worker block up to 20 ms
     * per 512-sample fetch frame (up to 40 ms per 64 ms feed) behind the AFE
     * internal task, pushing it past real time and into multi-second wake
     * latency. Results are drained on the next feed or loop instead. */
    return afe_pump_fetch(session, callback, ctx, 0);
}

static void afe_worker_task(void *argument)
{
    ykv_afe_session_t *session = (ykv_afe_session_t *)argument;
    session->worker_running = true;
    for (;;) {
        const int room = session->feed_chunk - session->feed_fill;
        size_t take = 0U;
        (void)xSemaphoreTake(session->ring_lock, portMAX_DELAY);
        const size_t available = session->ring_used;
        take = available < (size_t)room ? available : (size_t)room;
        for (size_t i = 0U; i < take; ++i) {
            const int16_t *src = session->ring +
                session->ring_tail * YKV_AFE_INPUT_CHANNELS;
            int16_t *dst = session->feed +
                ((size_t)session->feed_fill + i) * YKV_AFE_INPUT_CHANNELS;
            memcpy(dst, src, YKV_AFE_INPUT_CHANNELS * sizeof(int16_t));
            session->ring_tail =
                (session->ring_tail + 1U) % AFE_RING_FRAMES;
        }
        session->ring_used -= take;
        (void)xSemaphoreGive(session->ring_lock);
        if (take == 0U) {
            if (!session->worker_stop) {
                vTaskDelay(pdMS_TO_TICKS(1));
                continue;
            }
        } else {
            session->feed_fill += (int)take;
            if (session->feed_fill < session->feed_chunk) continue;
            session->feed_fill = 0;
            if (!afe_feed_chunk_from_ring(session,
                                          session->worker_callback,
                                          session->worker_ctx)) {
                session->worker_stopped = true;
                break;
            }
            /* Yield to equal-priority work each chunk, and give the idle
             * task one tick every 8 chunks (~0.5 s) so the task watchdog is
             * never starved while the worker is busy. */
            session->worker_chunks++;
            if ((session->worker_chunks & 7U) == 0U) {
                vTaskDelay(pdMS_TO_TICKS(1));
            } else {
                vTaskDelay(0);
            }
            continue;
        }
        /* Finalization after capture stopped: pad the last feed chunk, feed
         * two silent frames so the 512-sample AFE fetch frames complete, then
         * close the NSNet2 32 ms frame. */
        if (session->feed_fill > 0) {
            const int pad = session->feed_chunk - session->feed_fill;
            memset(session->feed + (size_t)session->feed_fill *
                   YKV_AFE_INPUT_CHANNELS, 0,
                   (size_t)pad * YKV_AFE_INPUT_CHANNELS * sizeof(int16_t));
            session->fed_frames += (unsigned)session->feed_chunk;
            session->feed_fill = 0;
            (void)session->iface->feed(session->afe, session->feed);
            (void)afe_pump_fetch(session, session->worker_callback,
                                 session->worker_ctx, pdMS_TO_TICKS(100));
        }
        for (int n = 0; n < 2; ++n) {
            memset(session->feed, 0,
                   (size_t)session->feed_chunk * YKV_AFE_INPUT_CHANNELS *
                   sizeof(int16_t));
            (void)session->iface->feed(session->afe, session->feed);
            session->fed_frames += (unsigned)session->feed_chunk;
            (void)afe_pump_fetch(session, session->worker_callback,
                                 session->worker_ctx, pdMS_TO_TICKS(100));
        }
        ykv_afe_session_flush(session, session->worker_callback,
                              session->worker_ctx);
        break;
    }
    session->worker_stopped = true;
    xSemaphoreGive(session->worker_done);
    vTaskDeleteWithCaps(NULL);
}

esp_err_t ykv_afe_session_feed(ykv_afe_session_t *session,
                               const int16_t *mic0, const int16_t *mic1,
                               const int16_t *ref, size_t frames,
                               ykv_afe_block_fn callback, void *ctx,
                               bool *callback_stopped)
{
    if (callback_stopped != NULL) *callback_stopped = false;
    if (session == NULL || session->ring == NULL || mic0 == NULL ||
        mic1 == NULL || ref == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (session->worker != NULL) {
        if (session->worker_stopped) {
            if (callback_stopped != NULL) *callback_stopped = true;
            return ESP_OK;
        }
        if (session->worker_callback == NULL) {
            session->worker_callback = callback;
            session->worker_ctx = ctx;
        }
    }
    size_t at = 0U;
    while (at < frames) {
        (void)xSemaphoreTake(session->ring_lock, portMAX_DELAY);
        const size_t free_frames = AFE_RING_FRAMES - session->ring_used;
        size_t take = frames - at;
        if (take > free_frames) take = free_frames;
        for (size_t i = 0U; i < take; ++i) {
            int16_t *frame = session->ring +
                session->ring_head * YKV_AFE_INPUT_CHANNELS;
            frame[0] = mic0[at + i];
            frame[1] = mic1[at + i];
            frame[2] = 0;          /* N: unused channel */
            frame[3] = ref[at + i];/* R: playback reference */
            session->ring_head =
                (session->ring_head + 1U) % AFE_RING_FRAMES;
        }
        session->ring_used += take;
        if (session->ring_used > session->ring_peak_frames) {
            session->ring_peak_frames = (unsigned)session->ring_used;
        }
        (void)xSemaphoreGive(session->ring_lock);
        if (take < frames - at) {
            session->dropped_input_frames +=
                (unsigned)(frames - at - take);
        }
        at += take;
        if (take == 0U) break;
        if (session->worker == NULL) {
            /* Synchronous fallback for callers without a worker. */
            if (session->feed_fill >= session->feed_chunk) {
                if (!afe_feed_chunk_from_ring(session, callback, ctx)) {
                    if (callback_stopped != NULL) *callback_stopped = true;
                    return ESP_OK;
                }
            }
        }
    }
    if (session->worker != NULL && session->worker_stopped) {
        if (callback_stopped != NULL) *callback_stopped = true;
    }
    return ESP_OK;
}

bool ykv_afe_session_stopped(const ykv_afe_session_t *session)
{
    return session != NULL && session->worker_stopped;
}

static bool afe_consume_fetch(ykv_afe_session_t *session,
                              afe_fetch_result_t *result,
                              ykv_afe_block_fn callback, void *ctx)
{
    if (result == NULL || result->ret_value == ESP_FAIL) return true;
    const int data_bytes = result->data_size;
    if (result->data == NULL || data_bytes <= 0) return true;
    const size_t count = (size_t)data_bytes / sizeof(int16_t);
    session->fetched_samples += (unsigned)count;
    size_t pos = 0U;
    while (pos < count) {
        const int ns_chunk = session->ns_iface->get_samp_chunksize(session->ns);
        const size_t room_ns = (size_t)ns_chunk - (size_t)session->ns_fill;
        size_t take_ns = count - pos;
        if (take_ns > room_ns) take_ns = room_ns;
        memcpy(session->ns_in + session->ns_fill, result->data + pos,
               take_ns * sizeof(int16_t));
        session->ns_fill += (int)take_ns;
        pos += take_ns;
        if (session->ns_fill < ns_chunk) continue;
        ykv_afe_frame_info_t info;
        info.speech = result->vad_state == VAD_SPEECH;
        info.volume_dbfs = result->data_volume;
        info.trigger_channel = result->trigger_channel_id;
        session->ns_fill = 0;
        if (!afe_process_ns_frame(session, session->ns_in, &info,
                                  callback, ctx)) {
            return false;
        }
    }
    return true;
}

void ykv_afe_session_finish(ykv_afe_session_t *session,
                            ykv_afe_block_fn callback, void *ctx)
{
    if (session == NULL || session->afe == NULL || session->iface == NULL ||
        session->ns == NULL) return;
    if (session->worker != NULL) {
        if (!session->worker_stopped) {
            session->worker_stop = true;
            (void)xSemaphoreTake(session->worker_done, pdMS_TO_TICKS(3000));
        }
        return;
    }
    /* Pad the final feed chunk, then feed a couple of silent AFE chunks so
     * the internal 512-sample fetch frames drain completely. */
    if (session->feed_fill > 0) {
        const int pad = session->feed_chunk - session->feed_fill;
        memset(session->feed + (size_t)session->feed_fill *
               YKV_AFE_INPUT_CHANNELS, 0,
               (size_t)pad * YKV_AFE_INPUT_CHANNELS * sizeof(int16_t));
        session->iface->feed(session->afe, session->feed);
        session->feed_fill = 0;
        session->fed_frames += (unsigned)session->feed_chunk;
    }
    for (int n = 0; n < 2; ++n) {
        memset(session->feed, 0,
               (size_t)session->feed_chunk * YKV_AFE_INPUT_CHANNELS *
               sizeof(int16_t));
        session->iface->feed(session->afe, session->feed);
        session->fed_frames += (unsigned)session->feed_chunk;
        if (!afe_pump_fetch(session, callback, ctx, pdMS_TO_TICKS(100))) {
            goto flush_ns;
        }
    }
flush_ns:
    ykv_afe_session_flush(session, callback, ctx);
}

static void ykv_afe_session_flush(ykv_afe_session_t *session,
                                  ykv_afe_block_fn callback, void *ctx)
{
    if (session == NULL || session->ns == NULL || callback == NULL) return;
    const int ns_chunk = session->ns_iface->get_samp_chunksize(session->ns);
    if (session->ns_fill > 0 && session->ns_fill < ns_chunk) {
        /* Silence-pad the final partial NSNet2 frame; only the real pending
         * samples below are emitted so WAV duration stays honest. */
        const int real = session->ns_fill;
        memset(session->ns_in + real, 0,
               (size_t)(ns_chunk - real) * sizeof(int16_t));
        session->ns_iface->process(session->ns, session->ns_in,
                                   session->ns_out);
        if (session->pending_length + (size_t)ns_chunk <=
            session->pending_capacity) {
            memcpy(session->pending + session->pending_length,
                   session->ns_out, (size_t)real * sizeof(int16_t));
            session->pending_length += (size_t)real;
        }
        session->ns_fill = 0;
    }
    ykv_afe_frame_info_t info = {.speech = false, .volume_dbfs = 0.0f,
                                 .trigger_channel = 0};
    size_t consumed = 0U;
    while (session->pending_length - consumed >= AFE_BLOCK_SAMPLES) {
        if (!afe_emit_block(session, session->pending + consumed,
                            AFE_BLOCK_SAMPLES, &info, callback, ctx)) {
            consumed += AFE_BLOCK_SAMPLES;
            break;
        }
        consumed += AFE_BLOCK_SAMPLES;
    }
    session->pending_length -= consumed;
    if (session->pending_length != 0U) {
        memmove(session->pending, session->pending + consumed,
                session->pending_length * sizeof(int16_t));
    }
}

void ykv_afe_session_stats(const ykv_afe_session_t *session,
                           ykv_afe_stats_t *stats)
{
    if (session == NULL || stats == NULL) return;
    stats->fed_frames = session->fed_frames;
    stats->fetched_samples = session->fetched_samples;
    stats->emitted_blocks = session->emitted_blocks;
    stats->vad_speech_blocks = session->vad_speech_blocks;
    stats->feed_chunk = session->feed_chunk;
    stats->fetch_chunk = session->fetch_chunk;
    stats->feed_max_us = session->feed_max_us;
    stats->feed_total_us = session->feed_total_us;
    stats->feed_calls = session->feed_calls;
    stats->fetch_max_us = session->fetch_max_us;
    stats->ns_max_us = session->ns_max_us;
    stats->ns_total_us = session->ns_total_us;
    stats->ns_calls = session->ns_calls;
    stats->dropped_input_frames = session->dropped_input_frames;
    stats->ring_peak_ms = (session->ring_peak_frames * 1000U) /
                          (unsigned)YKV_AFE_SAMPLE_RATE;
}

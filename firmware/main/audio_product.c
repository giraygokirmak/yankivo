/* Product extension compiled in audio.c so the H1 diagnostic globals remain
 * owned by one module and the same session mutex protects all sessions.
 * No secondary s_capture memory is allocated here. */
#include "audio_dsp.h"
#include "wake_tone.h"
#include "esp_attr.h"

/* Playback reference ring for future full-duplex/AEC operation. The current
 * product policy is half-duplex (no barge-in), so during a capture-only
 * session the ring is empty and the reference channel is zero. The path is
 * always wired so enabling barge-in later does not change the AFE format. */
#define AUDIO_REF_RING_SAMPLES 2048U
/* 4 KiB playback-reference ring: CPU-only, long-lived static state in PSRAM
 * BSS (memory_plan.h) so internal SRAM stays available for DMA and stacks. */
static EXT_RAM_BSS_ATTR int16_t s_ref_ring[AUDIO_REF_RING_SAMPLES];
static size_t s_ref_head;
static size_t s_ref_tail;
static size_t s_ref_used;
static uint32_t s_ref_phase;
static bool s_ref_ready;

static void audio_ref_reset(void)
{
    s_ref_head = 0U;
    s_ref_tail = 0U;
    s_ref_used = 0U;
    s_ref_phase = 0U;
    s_ref_ready = true;
}

static void audio_ref_push_playback(const uint8_t *data, size_t length)
{
    if (!s_ref_ready) audio_ref_reset();
    if (data == NULL || length < 8U) return;
    const size_t frames = length / 8U;
    const int32_t *input = (const int32_t *)data;
    /* Lightweight 3:1 reference decimation: the playback path must not run
     * the capture FIR or it steals time from the real-time I2S TX pacer.
     * The AEC reference only needs a 16 kHz copy of what was sent. */
    for (size_t i = 0U; i < frames; ++i) {
        if (++s_ref_phase < 3U) continue;
        s_ref_phase = 0U;
        const int32_t left = input[2U * i] >> 16;
        const int32_t right = input[2U * i + 1U] >> 16;
        int32_t mixed = (left + right) / 2;
        if (mixed > 32767) mixed = 32767;
        if (mixed < -32768) mixed = -32768;
        if (s_ref_used == AUDIO_REF_RING_SAMPLES) {
            s_ref_tail = (s_ref_tail + 1U) % AUDIO_REF_RING_SAMPLES;
            --s_ref_used;
        }
        s_ref_ring[s_ref_head] = (int16_t)mixed;
        s_ref_head = (s_ref_head + 1U) % AUDIO_REF_RING_SAMPLES;
        ++s_ref_used;
    }
}

static void audio_ref_pop(int16_t *out, size_t frames)
{
    for (size_t i = 0U; i < frames; ++i) {
        if (s_ref_used == 0U) {
            out[i] = 0;
        } else {
            out[i] = s_ref_ring[s_ref_tail];
            s_ref_tail = (s_ref_tail + 1U) % AUDIO_REF_RING_SAMPLES;
            --s_ref_used;
        }
    }
}

/* Prefill the reference ring with silence so the reference is delayed by the
 * requested number of 16 kHz samples relative to the TX writes (DMA/acoustic
 * path latency). Must be called right after audio_ref_reset(). */
static void audio_ref_prefill(size_t frames)
{
    size_t count = frames;
    if (count > AUDIO_REF_RING_SAMPLES) count = AUDIO_REF_RING_SAMPLES;
    for (size_t i = 0U; i < count; ++i) {
        s_ref_ring[s_ref_head] = 0;
        s_ref_head = (s_ref_head + 1U) % AUDIO_REF_RING_SAMPLES;
        ++s_ref_used;
    }
}

typedef struct {
    ykv_afe_block_fn callback;
    void *ctx;
    uint8_t *destination;
    size_t capacity;
    size_t written;
    unsigned emitted;
    unsigned vad_speech;
    volatile const bool *stop;
    bool stopped;
    bool capacity_error;
} afe_capture_ctx_t;

static bool afe_capture_block(const int16_t *samples, size_t count,
                              const ykv_afe_frame_info_t *info, void *opaque)
{
    afe_capture_ctx_t *ctx = (afe_capture_ctx_t *)opaque;
    if (ctx->stop != NULL && *ctx->stop) {
        ctx->stopped = true;
        return false;
    }
    if (info != NULL && info->speech) ++ctx->vad_speech;
    ++ctx->emitted;
    if (ctx->callback == NULL) {
        if (ctx->written + count * sizeof(int16_t) > ctx->capacity) {
            ctx->capacity_error = true;
            ctx->stopped = true;
            return false;
        }
        memcpy(ctx->destination + ctx->written, samples,
               count * sizeof(int16_t));
        ctx->written += count * sizeof(int16_t);
    } else if (!ctx->callback(samples, count, info, ctx->ctx)) {
        ctx->stopped = true;
        return false;
    }
    return true;
}

esp_err_t audio_product_capture_afe_pcm(uint8_t *destination, size_t *length,
                                        size_t capacity, unsigned duration_ms,
                                        volatile const bool *stop,
                                        ykv_afe_block_fn callback,
                                        void *ctx,
                                        audio_afe_capture_info_t *info)
{
    if (length != NULL) *length = 0U;
    if (info != NULL) memset(info, 0, sizeof(*info));
    if (s_tone_worker_shutdown_failed || !s_ready || destination == NULL ||
        length == NULL || duration_ms == 0U ||
        duration_ms > (callback == NULL ? 30000U : 3600000U) ||
        capacity < AUDIO_PRODUCT_PCM_BYTES ||
        (callback == NULL && capacity < (size_t)(duration_ms / 10U) * AUDIO_PRODUCT_PCM_BYTES)) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* Creating AFE + models takes hundreds of milliseconds. Do it before I2S
     * RX starts so its 4-block DMA queue cannot overflow while the session
     * is being built. */
    esp_err_t result = ESP_OK;
    ykv_afe_session_t *afe = NULL;
    const char *afe_error = NULL;
    result = ykv_afe_session_open(&afe, &afe_error);
    if (result != ESP_OK) {
        uart_bridge_logf("AFE capture open failed: %s (%ld)",
                         afe_error != NULL ? afe_error : "unknown",
                         (long)result);
    }
    if (result == ESP_OK) result = channels_disable(false);
    if (result == ESP_OK) result = request_amplifier(false, false);
    if (result == ESP_OK) result = preload_all_silence();
    if (result == ESP_OK) result = i2s_channel_enable(s_tx);
    if (result == ESP_OK) { s_tx_enabled = true; result = i2s_channel_enable(s_rx); }
    if (result == ESP_OK) s_rx_enabled = true;
    const uint32_t overflow_start = s_rx_dma_overflow_count;
    for (unsigned discard = 0; discard < AUDIO_STARTUP_DISCARD_BLOCKS && result == ESP_OK; ++discard) {
        result = read_long_block(s_rx_discard);
    }
    /* Capture-only sessions are half-duplex today: discard any stale playback
     * reference tail so the AEC reference starts at silence. */
    audio_ref_reset();
    audio_dsp_converter_t conv0;
    audio_dsp_converter_t conv1;
    audio_dsp_converter_init(&conv0);
    audio_dsp_converter_init(&conv1);
    afe_capture_ctx_t capture = {
        .callback = callback, .ctx = ctx, .destination = destination,
        .capacity = capacity, .stop = stop,
    };
    const unsigned total_blocks = duration_ms / 10U;
    size_t written = 0U;
    unsigned fed_blocks = 0U;
    for (unsigned block = 0; block < total_blocks && result == ESP_OK; ++block) {
        if (stop != NULL && *stop) break;
        result = read_long_block(s_rx_discard);
        if (result != ESP_OK) break;
        const int32_t *source = (const int32_t *)s_rx_discard;
        int16_t mic0[AUDIO_PRODUCT_BLOCK_SAMPLES];
        int16_t mic1[AUDIO_PRODUCT_BLOCK_SAMPLES];
        int16_t ref[AUDIO_PRODUCT_BLOCK_SAMPLES];
        const size_t produced0 = audio_dsp_convert_slot_s32(
            &conv0, source, 2U, 0U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic0);
        const size_t produced1 = audio_dsp_convert_slot_s32(
            &conv1, source, 2U, 1U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic1);
        audio_ref_pop(ref, AUDIO_PRODUCT_BLOCK_SAMPLES);
        if (produced0 != AUDIO_PRODUCT_BLOCK_SAMPLES ||
            produced1 != AUDIO_PRODUCT_BLOCK_SAMPLES) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        ++fed_blocks;
        bool stopped = false;
        result = ykv_afe_session_feed(afe, mic0, mic1, ref,
                                      AUDIO_PRODUCT_BLOCK_SAMPLES,
                                      afe_capture_block, &capture, &stopped);
        if (stopped || capture.stopped || ykv_afe_session_stopped(afe)) break;
    }
    const bool was_stopped = capture.stopped || ykv_afe_session_stopped(afe);
    if (result == ESP_OK && !was_stopped && afe != NULL) {
        /* Stop I2S before the AFE drain: finishing can take ~100 ms and
         * leaving RX enabled without a reader overflows its 40 ms DMA queue,
         * which used to surface as a false "audio_unavailable" failure. */
        const esp_err_t drain_disable = channels_disable(false);
        if (result == ESP_OK) result = drain_disable;
        /* Push enough zero frames to flush the last partial feed/fetch frame,
         * then close the NSNet2 32 ms frame. This does not extend the session
         * beyond the requested duration. */
        ykv_afe_session_finish(afe, afe_capture_block, &capture);
    }
    written = capture.callback == NULL ? capture.written
                                       : (size_t)capture.emitted *
                                         AUDIO_PRODUCT_BLOCK_SAMPLES *
                                         sizeof(int16_t);
    (void)fed_blocks;
    if (capture.capacity_error && result == ESP_OK) result = ESP_ERR_INVALID_SIZE;
    if (afe != NULL) {
        ykv_afe_stats_t stats;
        ykv_afe_session_stats(afe, &stats);
        uart_bridge_logf("AFE-CAP: emitted=%u vad_speech=%u fed=%u fetched=%u "
                         "feed_chunk=%d fetch_chunk=%d feed_max_us=%u feed_avg_us=%u "
                         "ns_max_us=%u ns_avg_us=%u ns_calls=%u dropped_in=%u ring_peak_ms=%u",
                         (unsigned)stats.emitted_blocks,
                         (unsigned)stats.vad_speech_blocks,
                         (unsigned)stats.fed_frames,
                         (unsigned)stats.fetched_samples,
                         stats.feed_chunk, stats.fetch_chunk,
                         stats.feed_max_us,
                         stats.feed_calls != 0U
                             ? stats.feed_total_us / stats.feed_calls : 0U,
                         stats.ns_max_us,
                         stats.ns_calls != 0U
                             ? stats.ns_total_us / stats.ns_calls : 0U,
                         stats.ns_calls,
                         stats.dropped_input_frames,
                         stats.ring_peak_ms);
        if (info != NULL) {
            info->vad_speech_blocks = capture.vad_speech;
            info->emitted_blocks = capture.emitted;
            info->fed_frames = (unsigned)stats.fed_frames;
        }
        ykv_afe_session_close(afe);
    }
    const esp_err_t disable_result = channels_disable(false);
    if (result == ESP_OK) result = disable_result;
    /* AFE feed/fetch plus NSNet2 can occasionally exceed one RX DMA quantum
     * under Wi-Fi load. Preserve the captured PCM and report the dropped
     * count instead of failing the whole capture as "audio unavailable". */
    if (s_rx_dma_overflow_count != overflow_start) {
        uart_bridge_logf("AFE-CAP: rx_overflow_delta=%u blocks_dropped (kept capture)",
                         (unsigned)(s_rx_dma_overflow_count - overflow_start));
    }
    *length = written;
    xSemaphoreGive(s_lock);
    return result;
}

/* The HTTP receiver fills a WAV ring buffer; the decode task drains it and
 * writes I2S blocks synchronously, so network jitter is absorbed before the
 * real-time decode path and no second PCM ring/task is needed. */

static bool s_product_playing;
static bool s_cast_playing;
static volatile esp_err_t s_play_error;
/* One-line playback telemetry: wall time of the session and DMA underruns so a
 * slow upload or a starved TX queue is visible in the serial log. */
static int64_t s_play_start_us;
static uint32_t s_play_ovf_start;
static uint32_t s_play_active_ovf_start;
static uint32_t s_play_dma_start;
static uint32_t s_play_nonsilent_start;

esp_err_t audio_product_capture_pcm(uint8_t *destination, size_t *length,
                                    size_t capacity, unsigned duration_ms,
                                    unsigned slot,
                                    volatile const bool *stop,
                                    audio_product_block_fn callback,
                                    void (*raw_block)(const uint8_t *, size_t, void *),
                                    void *ctx)
{
    if (length != NULL) *length = 0U;
    if (s_tone_worker_shutdown_failed || !s_ready || destination == NULL ||
        length == NULL || slot > 1U ||
        duration_ms == 0U || duration_ms > (callback == NULL ? 30000U : 3600000U) ||
        capacity < AUDIO_PRODUCT_PCM_BYTES ||
        (callback == NULL && capacity < (size_t)(duration_ms / 10U) * AUDIO_PRODUCT_PCM_BYTES))
        return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t result = channels_disable(false);
    if (result == ESP_OK) result = request_amplifier(false, false);
    if (result == ESP_OK) result = preload_all_silence();
    if (result == ESP_OK) result = i2s_channel_enable(s_tx);
    if (result == ESP_OK) { s_tx_enabled = true; result = i2s_channel_enable(s_rx); }
    if (result == ESP_OK) s_rx_enabled = true;
    const uint32_t overflow_start = s_rx_dma_overflow_count;
    for (unsigned discard = 0; discard < AUDIO_STARTUP_DISCARD_BLOCKS && result == ESP_OK; ++discard) {
        result = read_long_block(s_rx_discard);
    }
    /* One converter per capture session; its FIR history and decimation phase
     * must survive every 10 ms block so the selected slot stays continuous. */
    audio_dsp_converter_t converter;
    audio_dsp_converter_init(&converter);
    unsigned max_dsp_us = 0U;
    size_t written = 0U;
    const unsigned total_blocks = duration_ms / 10U;
    for (unsigned block = 0; block < total_blocks && result == ESP_OK; ++block) {
        /* A stop request ends the recording at the last complete stolen block;
         * partial captures stay valid and the caller judges the minimum length. */
        if (stop != NULL && *stop) break;
        /* Reuse the existing 3.84 KiB RX block instead of putting it on the
         * capture task stack: the session lock already owns it exclusively,
         * and moving it off the stack keeps 12 KiB STT tasks well within
         * their measured water mark. */
        result = read_long_block(s_rx_discard);
        if (result != ESP_OK) break;
        int16_t out[AUDIO_PRODUCT_BLOCK_SAMPLES];
        const int32_t *source = (const int32_t *)s_rx_discard;
        const int64_t dsp_started_us = esp_timer_get_time();
        const size_t produced = audio_dsp_convert_slot_s32(
            &converter, source, 2U, slot, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, out);
        const int64_t dsp_elapsed_us = esp_timer_get_time() - dsp_started_us;
        const unsigned dsp_us = dsp_elapsed_us <= 0 ? 0U :
            ((uint64_t)dsp_elapsed_us > UINT32_MAX ? UINT32_MAX :
             (unsigned)dsp_elapsed_us);
        if (dsp_us > max_dsp_us) max_dsp_us = dsp_us;
        /* Per-block conversion CPU telemetry stays off the production capture
         * path: the CAP-SES session summary reports max_us without emitting a
         * serial line every 10 ms block. */
        if (produced != AUDIO_PRODUCT_BLOCK_SAMPLES) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (callback == NULL) {
            if (written + sizeof(out) > capacity) { result = ESP_ERR_INVALID_SIZE; break; }
            memcpy(destination + written, out, sizeof(out));
        }
        written += sizeof(out); /* Logical byte count for either mode. */
        if (callback != NULL && !callback(out, ctx)) break;
        if (raw_block != NULL) raw_block(s_rx_discard, AUDIO_RAW_BLOCK_BYTES, ctx);
    }
    const esp_err_t disable_result = channels_disable(false);
    if (result == ESP_OK) result = disable_result;
    if (result == ESP_OK && s_rx_dma_overflow_count != overflow_start) result = ESP_ERR_INVALID_STATE;
    uart_bridge_logf("CAP-SES: blocks=%u max_us=%u stack=%u ovf=%u",
                     (unsigned)(written / sizeof(int16_t) / AUDIO_PRODUCT_BLOCK_SAMPLES),
                     (unsigned)max_dsp_us,
                     (unsigned)uxTaskGetStackHighWaterMark(NULL),
                     (unsigned)(s_rx_dma_overflow_count - overflow_start));
    *length = written;
    xSemaphoreGive(s_lock);
    return result;
}

esp_err_t audio_product_capture_pcm_2slot(uint8_t *destination, size_t *length,
                                          size_t capacity, unsigned duration_ms,
                                          volatile const bool *stop,
                                          audio_product_block2_fn callback,
                                          void *ctx)
{
    (void)destination;
    (void)capacity;
    if (length != NULL) *length = 0U;
    if (s_tone_worker_shutdown_failed || !s_ready || length == NULL ||
        duration_ms == 0U || duration_ms > 3600000U || callback == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t result = channels_disable(false);
    if (result == ESP_OK) result = request_amplifier(false, false);
    if (result == ESP_OK) result = preload_all_silence();
    if (result == ESP_OK) result = i2s_channel_enable(s_tx);
    if (result == ESP_OK) { s_tx_enabled = true; result = i2s_channel_enable(s_rx); }
    if (result == ESP_OK) s_rx_enabled = true;
    const uint32_t overflow_start = s_rx_dma_overflow_count;
    for (unsigned discard = 0; discard < AUDIO_STARTUP_DISCARD_BLOCKS && result == ESP_OK; ++discard) {
        result = read_long_block(s_rx_discard);
    }
    audio_dsp_converter_t conv0;
    audio_dsp_converter_t conv1;
    audio_dsp_converter_init(&conv0);
    audio_dsp_converter_init(&conv1);
    unsigned max_dsp_us = 0U;
    const unsigned total_blocks = duration_ms / 10U;
    for (unsigned block = 0; block < total_blocks && result == ESP_OK; ++block) {
        if (stop != NULL && *stop) break;
        result = read_long_block(s_rx_discard);
        if (result != ESP_OK) break;
        int16_t mic0[AUDIO_PRODUCT_BLOCK_SAMPLES];
        int16_t mic1[AUDIO_PRODUCT_BLOCK_SAMPLES];
        const int32_t *source = (const int32_t *)s_rx_discard;
        const int64_t dsp_started_us = esp_timer_get_time();
        const size_t produced0 = audio_dsp_convert_slot_s32(
            &conv0, source, 2U, 0U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic0);
        const size_t produced1 = audio_dsp_convert_slot_s32(
            &conv1, source, 2U, 1U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic1);
        const int64_t dsp_elapsed_us = esp_timer_get_time() - dsp_started_us;
        const unsigned dsp_us = dsp_elapsed_us <= 0 ? 0U :
            ((uint64_t)dsp_elapsed_us > UINT32_MAX ? UINT32_MAX :
             (unsigned)dsp_elapsed_us);
        if (dsp_us > max_dsp_us) max_dsp_us = dsp_us;
        if (produced0 != AUDIO_PRODUCT_BLOCK_SAMPLES ||
            produced1 != AUDIO_PRODUCT_BLOCK_SAMPLES) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (!callback(mic0, mic1, AUDIO_PRODUCT_BLOCK_SAMPLES, ctx)) break;
    }
    const esp_err_t disable_result = channels_disable(false);
    if (result == ESP_OK) result = disable_result;
    if (result == ESP_OK && s_rx_dma_overflow_count != overflow_start) result = ESP_ERR_INVALID_STATE;
    uart_bridge_logf("CAP-SES2: max_us=%u stack=%u ovf=%u",
                     (unsigned)max_dsp_us,
                     (unsigned)uxTaskGetStackHighWaterMark(NULL),
                     (unsigned)(s_rx_dma_overflow_count - overflow_start));
    xSemaphoreGive(s_lock);
    return result;
}

static esp_err_t product_start_rx_drainer(void)
{
    if (s_product_playing) return ESP_ERR_INVALID_STATE;
    if (s_tone_rx_done != NULL) (void)xSemaphoreTake(s_tone_rx_done, 0);
    s_tone_rx_stop = false;
    s_tone_rx_drain_errors = 0;
    s_tone_read_started = false;
    s_tone_read_count = 0;
    s_tone_last_read_error = 0;
    if (s_tone_rx_task == NULL) {
        QueueHandle_t command = NULL;
        QueueHandle_t done = NULL;
        if (s_tone_rx_command != NULL || s_tone_rx_done != NULL) {
            if (s_tone_rx_command == NULL) vSemaphoreDelete(s_tone_rx_done);
            else vSemaphoreDelete(s_tone_rx_command);
            s_tone_rx_command = NULL;
            s_tone_rx_done = NULL;
        }
        command = xSemaphoreCreateBinary();
        done = xSemaphoreCreateBinary();
        if (command == NULL || done == NULL) {
            if (command != NULL) vSemaphoreDelete(command);
            if (done != NULL) vSemaphoreDelete(done);
            return ESP_ERR_NO_MEM;
        }
        s_tone_rx_command = command;
        s_tone_rx_done = done;
        /* Keep the full-duplex RX drainer on the same core as the Wi-Fi/
         * lwIP tasks. It is priority 20 and wakes every I2S block; leaving it
         * unpinned let it preempt the core-0 playback pacer or run on core 1
         * beside the pacer, and a blocked read could stall the TX pacing. */
        if (xTaskCreatePinnedToCore(tone_rx_discard_task, "product_rx", 3072,
                                    NULL, 20, &s_tone_rx_task, 0) != pdPASS) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (s_tone_rx_command == NULL || s_tone_rx_done == NULL) return ESP_ERR_INVALID_STATE;
    xSemaphoreGive(s_tone_rx_command);
    const int64_t deadline = esp_timer_get_time() + 150000;
    while ((!s_tone_read_started || s_tone_read_count == 0) &&
           esp_timer_get_time() < deadline) {
        if (s_tone_rx_drain_errors != 0) return ESP_ERR_INVALID_STATE;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return s_tone_read_count > 0 && s_tone_rx_drain_errors == 0 ? ESP_OK : ESP_ERR_TIMEOUT;
}

/* Both flush commands precede polling: i2s_channel_write drains the driver's
 * completion-pointer queue. Only afterward does success permit amp-off. */
static size_t s_product_write_offset;

static esp_err_t product_write_block(const uint8_t *data, size_t length)
{
    size_t written = 0U;
    s_tx_software_writing = true;
    esp_err_t result = i2s_channel_write(s_tx, data, length, &written, pdMS_TO_TICKS(100));
    s_tx_software_writing = false;
    if (result != ESP_OK) {
        uart_bridge_logf("TTS-WRITE: len=%u written=%u result=%d",
                         (unsigned)length, (unsigned)written, (int)result);
        return result;
    }
    if (written != length) return ESP_ERR_TIMEOUT;
    /* Keep the decimated output reference for AEC. In the current
     * half-duplex policy capture never runs while this ring is non-empty;
     * the reference still tracks the real TX stream so enabling future
     * barge-in does not change the AFE input contract. */
    audio_ref_push_playback(data, length);
    /* An AirPlay session also runs a concurrent capture that drains the RX path,
     * so the persistent playback RX drainer is not reading on its behalf. */
    if (s_cast_playing) return ESP_OK;
    s_product_write_offset = (s_product_write_offset + written) % AUDIO_BLOCK_BYTES;
    return s_tone_rx_drain_errors == 0 ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t product_stop_audio(bool rx_command_sent, esp_err_t original,
                                    bool drain_on_success)
{
    if (drain_on_success && original == ESP_OK && s_tx_enabled) {
        uint32_t *marker = (uint32_t *)s_tx_block;
        marker[0] = 0x01020304U;
        marker[1] = 0U;
        marker[2] = 0x01020305U;
        marker[3] = 0U;
        memset(marker + 4, 0, AUDIO_BLOCK_BYTES - 4U * sizeof(uint32_t));
        s_tx_end_marker_sent_count = 0U;
        s_tx_final_silence_sent_count = 0U;
        /* Fill the partially written DMA block with silence first so the end
         * marker starts exactly at a descriptor boundary; otherwise its bytes
         * straddle two blocks, the content match in dma_sent never fires and
         * teardown times out. Interpolated (non 16/24/48 kHz) audio does not
         * end on a 10 ms frame boundary. */
        if (s_product_write_offset != 0U) {
            original = product_write_block(s_silence,
                                           AUDIO_BLOCK_BYTES - s_product_write_offset);
        }
        if (original == ESP_OK) original = product_write_block(s_tx_block, AUDIO_BLOCK_BYTES);
        if (original == ESP_OK) original = product_write_block(s_silence, AUDIO_BLOCK_BYTES);
        s_tx_observe_final_silence = original == ESP_OK;
        if (original == ESP_OK) {
            original = wait_dma_sent(&s_tx_end_marker_sent_count, 0U, 1U) &&
                       wait_dma_sent(&s_tx_final_silence_sent_count, 0U, 1U)
                     ? ESP_OK : ESP_ERR_TIMEOUT;
            if (original != ESP_OK) {
                uart_bridge_logf("TTS-STOP: marker=%u silence=%u dma timeout",
                                 (unsigned)s_tx_end_marker_sent_count,
                                 (unsigned)s_tx_final_silence_sent_count);
            }
        } else {
            uart_bridge_logf("TTS-STOP: tail write result=%d", (int)original);
        }
        s_tx_observe_final_silence = false;
    }
    if (rx_command_sent) {
        s_tone_rx_stop = true;
        if (s_tone_rx_done == NULL ||
            xSemaphoreTake(s_tone_rx_done, pdMS_TO_TICKS(250)) != pdTRUE) {
            s_tone_worker_shutdown_failed = true;
            uart_bridge_logf("TTS-STOP: rx drainer did not stop (errors=%u reads=%u)",
                             (unsigned)s_tone_rx_drain_errors,
                             (unsigned)s_tone_read_count);
            if (original == ESP_OK) original = ESP_ERR_TIMEOUT;
        }
    }
    const esp_err_t disable = channels_disable(true);
    if (original == ESP_OK && s_tone_rx_drain_errors != 0) original = ESP_ERR_INVALID_STATE;
    if (original == ESP_OK) original = disable;
    if (disable != ESP_OK) {
        /* Never erase a failed low-side observation or reuse a live worker. */
        s_tone_worker_shutdown_failed = true;
        uart_bridge_logf("Audio cleanup: operation=%d disable=%d amp_state=%d",
                         (int)original, (int)disable, (int)board_amplifier_requested());
        if (original == ESP_OK) original = disable;
    }
    return original;
}

esp_err_t audio_playback_start(void)
{
    if (!s_ready || s_product_playing || s_tone_worker_shutdown_failed) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_play_error = ESP_OK;
    esp_err_t result = channels_disable(false);
    if (result == ESP_OK) result = request_amplifier(false, false);
    if (result == ESP_OK) result = preload_all_silence();
    if (result == ESP_OK) result = i2s_channel_enable(s_tx);
    if (result == ESP_OK) { s_tx_enabled = true; result = i2s_channel_enable(s_rx); }
    if (result == ESP_OK) s_rx_enabled = true;
    bool rx_command_sent = false;
    if (result == ESP_OK) {
        result = product_start_rx_drainer();
        rx_command_sent = s_tone_read_started;
    }
    /* PCM is validated before this callback. Only this verified playback opens
     * the amplifier; boot, capture, HTTP/JSON/WAV failures leave it disabled. */
    if (result == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(6));
        result = request_amplifier(true, false);
    }
    if (result != ESP_OK) {
        result = product_stop_audio(rx_command_sent, result, false);
        /* No playback was published; return the lock on this failure path. */
        xSemaphoreGive(s_lock);
        return result;
    }
    s_product_playing = true;
    s_play_start_us = esp_timer_get_time();
    s_play_ovf_start = s_tx_all_queue_overflow_events;
    s_play_active_ovf_start = s_tx_queue_overflow_events;
    s_play_dma_start = s_tx_dma_sent_count;
    s_play_nonsilent_start = s_tx_nonsilent_sent_count;
    s_product_write_offset = 0U;
    audio_ref_reset();
    return ESP_OK;
}

esp_err_t audio_playback_write(const uint8_t *data, size_t length)
{
    if (!s_product_playing) return ESP_ERR_INVALID_STATE;
    if (s_play_error != ESP_OK) return s_play_error;
    if (s_tone_worker_shutdown_failed) return ESP_ERR_INVALID_STATE;
    const esp_err_t err = product_write_block(data, length);
    if (err == ESP_OK) sample_tx_pads();
    if (err != ESP_OK) s_play_error = err;
    return err;
}

esp_err_t audio_playback_finish(void)
{
    if (!s_product_playing) {
        esp_err_t amp_result = request_amplifier(false, false);
        if (amp_result != ESP_OK) s_tone_worker_shutdown_failed = true;
        return amp_result;
    }

    const uint32_t elapsed_ms =
        (uint32_t)((esp_timer_get_time() - s_play_start_us) / 1000);
    /* Sample the counter before the teardown tail: after the last PCM write the
     * DMA keeps replaying cleared (silent) descriptors, and those idle queue
     * evictions are not playback underruns (see dma_send_overflow). */
    const uint32_t dma_ovf = s_tx_all_queue_overflow_events - s_play_ovf_start;
    /* Active-write window only (s_tx_software_writing). Reported separately so
     * idle pointer-queue evictions are never mistaken for playback underruns. */
    const uint32_t dma_active_ovf = s_tx_queue_overflow_events - s_play_active_ovf_start;
    const uint32_t dma_blocks = s_tx_dma_sent_count - s_play_dma_start;
    const uint32_t pcm_blocks = s_tx_nonsilent_sent_count - s_play_nonsilent_start;
    const uint32_t pad_high = s_tx_pad_seen_high;
    const uint32_t pad_low = s_tx_pad_seen_low;
    const bool amp_high = s_amp_seen_high;
    const bool amp_low = s_amp_seen_low;
    esp_err_t result = s_play_error;
    if (result == ESP_OK) result = product_stop_audio(true, ESP_OK, true);
    else result = product_stop_audio(true, result, false);
    uart_bridge_logf("TTS-PLAY: ms=%u dma_ovf=%u dma_active=%u result=%d dma_blocks=%u "
                     "pcm_blocks=%u pad_high=%u pad_low=%u amp_high=%u amp_low=%u",
                     (unsigned)elapsed_ms, (unsigned)dma_ovf,
                     (unsigned)dma_active_ovf, (int)result,
                     (unsigned)dma_blocks, (unsigned)pcm_blocks,
                     (unsigned)pad_high, (unsigned)pad_low,
                     amp_high ? 1U : 0U, amp_low ? 1U : 0U);
    s_tx_pad_seen_high = 0U;
    s_tx_pad_seen_low = 0U;
    s_amp_seen_high = false;
    s_amp_seen_low = false;
    s_product_playing = false;
    xSemaphoreGive(s_lock);
    return result;
}

/* Short acknowledgement chime for an accepted wake-word recording start. The
 * PCM lives in flash (wake_tone_data.c); each 10 ms block is rendered with
 * integer copies into the shared TX block. The regular playback session owns
 * the audio lock and amplifier, and is fully finished before the STT capture
 * tries to take exclusive microphone control. */
_Static_assert(AUDIO_BLOCK_BYTES == YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES,
               "Wake tone block must match the shared TX DMA block");

/* ---- AirPlay full-duplex playback + AEC-referenced capture --------------
 * The AirPlay player task owns the audio session mutex for the whole playback
 * (registering itself as the lock owner), starts/stops TX/RX, and writes
 * I2S blocks. The capture task reads RX blocks concurrently and feeds the
 * wake AFE using the decimated TX reference ring. */
#define audio_airplay_REF_DELAY_SAMPLES 960U
static audio_dsp_converter_t s_cast_conv0;
static audio_dsp_converter_t s_cast_conv1;
static TaskHandle_t s_cast_owner;
static volatile bool s_cast_stop;
static volatile int s_cast_readers;
static volatile int s_cast_writers;
static uint32_t s_cast_ref_ppm;

void audio_airplay_ref_stretch(uint32_t ppm)
{
    s_cast_ref_ppm = ppm > 20000U ? 20000U : ppm;
}

bool audio_airplay_session_active(void)
{
    return s_cast_playing;
}

/* Interrupt the cast playback from another task (wake-word preemption). The
 * I2S write in progress returns within its 100 ms timeout and the media task
 * observes the stop flag at its next block. */
void audio_airplay_abort_session(void)
{
    s_cast_stop = true;
}

esp_err_t audio_airplay_session_start(void)
{
    /* The persistent product_rx drainer task is created lazily by the first
     * playback and stays parked on its command semaphore between sessions, so
     * its existence alone must not block AirPlay. Only an active product
     * playback (s_product_playing) owns RX; while AirPlay plays, its own
     * capture task reads RX directly and the parked drainer never receives a
     * command because product_start_rx_drainer() is not called here. */
    if (!s_ready || s_product_playing || s_tone_worker_shutdown_failed) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* Hand the session mutex to the playback task so it can release it when
     * playback ends or is stopped, exactly like audio_playback_start/finish. */
    s_cast_owner = xTaskGetCurrentTaskHandle();
    s_play_error = ESP_OK;
    esp_err_t result = channels_disable(false);
    if (result == ESP_OK) result = request_amplifier(false, false);
    if (result == ESP_OK) result = preload_all_silence();
    if (result == ESP_OK) result = i2s_channel_enable(s_tx);
    if (result == ESP_OK) {
        s_tx_enabled = true;
        result = i2s_channel_enable(s_rx);
    }
    if (result == ESP_OK) s_rx_enabled = true;
    if (result == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(6));
        result = request_amplifier(true, false);
    }
    if (result != ESP_OK) {
        (void)channels_disable(true);
        s_cast_owner = NULL;
        xSemaphoreGive(s_lock);
        return result;
    }
    s_cast_stop = false;
    s_product_playing = true;
    s_cast_playing = true;
    s_play_start_us = esp_timer_get_time();
    s_play_ovf_start = s_tx_all_queue_overflow_events;
    s_play_active_ovf_start = s_tx_queue_overflow_events;
    s_play_dma_start = s_tx_dma_sent_count;
    s_play_nonsilent_start = s_tx_nonsilent_sent_count;
    s_product_write_offset = 0U;
    audio_ref_reset();
    audio_ref_prefill(audio_airplay_REF_DELAY_SAMPLES);
    audio_dsp_converter_init(&s_cast_conv0);
    audio_dsp_converter_init(&s_cast_conv1);
    return ESP_OK;
}

esp_err_t audio_airplay_write_pcm(const uint8_t *data, size_t length)
{
    if (!s_cast_playing || data == NULL || length != AUDIO_BLOCK_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Track writers so session teardown waits for an in-flight blocking
     * i2s_channel_write() before product_stop_audio() disables TX/RX.
     * The stop flag is re-checked after publishing the writer so a teardown
     * that observed zero writers cannot miss a racing write. */
    s_cast_writers++;
    if (s_cast_stop) {
        s_cast_writers--;
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t result = audio_playback_write(data, length);
    s_cast_writers--;
    return result;
}

esp_err_t audio_airplay_read_block(int16_t mic0[AUDIO_PRODUCT_BLOCK_SAMPLES],
                                int16_t mic1[AUDIO_PRODUCT_BLOCK_SAMPLES],
                                int16_t ref[AUDIO_PRODUCT_BLOCK_SAMPLES])
{
    if (!s_cast_playing || s_cast_stop || mic0 == NULL || mic1 == NULL ||
        ref == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Track readers so session teardown can wait for the in-flight I2S RX
     * read before disabling the channel; disabling underneath a blocked
     * i2s_channel_read logs "The channel is not enabled" from the driver. */
    s_cast_readers++;
    const esp_err_t read = read_long_block(s_rx_discard);
    if (read != ESP_OK) {
        s_cast_readers--;
        return read;
    }
    const int32_t *source = (const int32_t *)s_rx_discard;
    const size_t produced0 = audio_dsp_convert_slot_s32(
        &s_cast_conv0, source, 2U, 0U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic0);
    const size_t produced1 = audio_dsp_convert_slot_s32(
        &s_cast_conv1, source, 2U, 1U, 3U * AUDIO_PRODUCT_BLOCK_SAMPLES, mic1);
    s_cast_readers--;
    if (produced0 != AUDIO_PRODUCT_BLOCK_SAMPLES ||
        produced1 != AUDIO_PRODUCT_BLOCK_SAMPLES) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* Optional drift compensation: duplicate/drop reference frames so the
     * AEC reference stays aligned with the RX capture clock. */
    if (s_cast_ref_ppm != 0U) {
        static uint32_t accumulator;
        accumulator += s_cast_ref_ppm;
        if (accumulator >= 1000000U) {
            accumulator -= 1000000U;
            int16_t skip[AUDIO_PRODUCT_BLOCK_SAMPLES];
            audio_ref_pop(skip, AUDIO_PRODUCT_BLOCK_SAMPLES);
        }
    }
    audio_ref_pop(ref, AUDIO_PRODUCT_BLOCK_SAMPLES);
    return ESP_OK;
}

esp_err_t audio_airplay_session_stop(void)
{
    if (!s_cast_playing) return ESP_OK;
    s_cast_stop = true;
    const TaskHandle_t owner = s_cast_owner;
    if (owner != NULL && owner != xTaskGetCurrentTaskHandle()) {
        /* Wait for the playback task to end the session itself. */
        for (unsigned i = 0U; i < 500U && s_cast_playing; ++i) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        return s_cast_playing ? ESP_ERR_TIMEOUT : ESP_OK;
    }
    if (owner != xTaskGetCurrentTaskHandle() && owner != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* s_cast_stop is already set: let any in-flight AirPlay wake capture read
     * and any AIrPlay TX block write return before product_stop_audio()
     * disables RX/TX. */
    for (unsigned i = 0U; i < 100U && s_cast_readers > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    for (unsigned i = 0U; i < 150U && s_cast_writers > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    const uint32_t elapsed_ms =
        (uint32_t)((esp_timer_get_time() - s_play_start_us) / 1000);
    esp_err_t result = s_play_error;
    if (result == ESP_OK) result = product_stop_audio(false, ESP_OK, true);
    else result = product_stop_audio(false, result, false);
    uart_bridge_logf("CAST-PLAY: ms=%u result=%d dma_ovf=%u dma_active=%u "
                     "dma_blocks=%u pcm_blocks=%u",
                     (unsigned)elapsed_ms, (int)result,
                     (unsigned)(s_tx_all_queue_overflow_events - s_play_ovf_start),
                     (unsigned)(s_tx_queue_overflow_events - s_play_active_ovf_start),
                     (unsigned)(s_tx_dma_sent_count - s_play_dma_start),
                     (unsigned)(s_tx_nonsilent_sent_count - s_play_nonsilent_start));
    s_tx_pad_seen_high = 0U;
    s_tx_pad_seen_low = 0U;
    s_amp_seen_high = false;
    s_amp_seen_low = false;
    s_product_playing = false;
    s_cast_playing = false;
    s_cast_owner = NULL;
    xSemaphoreGive(s_lock);
    return result;
}

esp_err_t audio_play_wake_tone(void)
{
    if (!s_ready || s_tone_worker_shutdown_failed) return ESP_ERR_INVALID_STATE;
    if (ykv_wake_tone_pcm_frames !=
        (size_t)YKV_WAKE_TONE_BLOCKS * YKV_WAKE_TONE_BLOCK_FRAMES) {
        return ESP_ERR_INVALID_STATE;
    }
    const int64_t started = esp_timer_get_time();
    esp_err_t result = audio_playback_start();
    if (result != ESP_OK) {
        uart_bridge_logf("WAKE-TONE: start error=%d", (int)result);
        return result;
    }
    unsigned blocks = 0U;
    for (size_t frame = 0U;
         frame < ykv_wake_tone_pcm_frames && result == ESP_OK;
         frame += YKV_WAKE_TONE_BLOCK_FRAMES) {
        const size_t rendered = ykv_wake_tone_render_block(
            ykv_wake_tone_pcm, ykv_wake_tone_pcm_frames, frame, s_tx_block,
            AUDIO_BLOCK_BYTES);
        if (rendered != YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        result = audio_playback_write(s_tx_block, rendered);
        ++blocks;
    }
    const esp_err_t finish = audio_playback_finish();
    if (result == ESP_OK) result = finish;
    uart_bridge_logf("WAKE-TONE: blocks=%u ms=%u result=%d",
                     blocks,
                     (unsigned)((esp_timer_get_time() - started) / 1000),
                     (int)result);
    return result;
}

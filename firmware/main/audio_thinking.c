#include "audio_thinking.h"
#include "audio.h"
#include "thinking_loop.h"
#include "uart_bridge.h"

#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

/* Single static prompt instance (no heap allocation): the task renders one
 * 10 ms block at a time from the flash PCM and blocks in the I2S write, so
 * the playback pacing is the audio device's own real-time clock. The prompt
 * (operator heartbeat.wav, 0.86 s) plays as a heartbeat: the whole sound with
 * a 20 ms taper at both edges, then a 0.60 s silent gap, repeated until
 * stopped. */
typedef struct {
    uint8_t block[YKV_THINKING_BLOCK_OUTPUT_BYTES];
    uint16_t levels[YKV_THINKING_LEVELS];
    volatile bool started;
    volatile esp_err_t start_result;
    volatile bool stop_requested;
    volatile bool finished;
    volatile unsigned level;
} thinking_ctx_t;

/* ~4.2 KiB render block + level table: CPU-only static state belongs in PSRAM
 * BSS (memory_plan.h); it is read/written only by the thinking task and the
 * status reader, never by DMA or NVS. */
static EXT_RAM_BSS_ATTR thinking_ctx_t s_thinking;
static volatile bool s_thinking_active;
/* Segment level 0..100 for the status indicator while the prompt runs. */
static volatile unsigned s_thinking_level;

static void thinking_task(void *argument)
{
    thinking_ctx_t *ctx = (thinking_ctx_t *)argument;
    /* The audio session mutex is taken by audio_playback_start() and must be
     * released by audio_playback_finish() in the same task. Doing both here
     * keeps that ownership rule intact and leaves the capture worker free to
     * exit at once. */
    const int64_t start_us = esp_timer_get_time();
    const esp_err_t started = audio_playback_start();
    ctx->start_result = started;
    ctx->started = true;
    if (started != ESP_OK) {
        uart_bridge_logf("THINK: start failed result=%d", (int)started);
        ctx->finished = true;
        s_thinking_active = false;
        vTaskDelete(NULL);
        return;
    }
    const size_t cycle = ykv_thinking_cycle_frames(ykv_thinking_pcm_frames);
    size_t cycle_pos = 0U;
    uint32_t elapsed = 0U;
    uint32_t beats = 0U;
    esp_err_t result = ESP_OK;
    while (!ctx->stop_requested) {
        const uint32_t gain = ykv_thinking_gain_q16(elapsed, YKV_THINKING_FADE_IN_FRAMES);
        const size_t bytes = ykv_thinking_render_beat(
            ykv_thinking_pcm, ykv_thinking_pcm_frames, cycle_pos,
            YKV_THINKING_EDGE_FRAMES, gain, ctx->block, sizeof(ctx->block));
        if (bytes == 0U) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        result = audio_playback_write(ctx->block, bytes);
        if (result != ESP_OK) break;
        const size_t next = cycle_pos + YKV_THINKING_BLOCK_SOURCE_FRAMES;
        if (next >= cycle) {
            cycle_pos = next - cycle;
            ++beats;
        } else {
            cycle_pos = next;
        }
        if (elapsed < YKV_THINKING_FADE_IN_FRAMES) {
            elapsed += YKV_THINKING_BLOCK_SOURCE_FRAMES;
            if (elapsed > YKV_THINKING_FADE_IN_FRAMES) elapsed = YKV_THINKING_FADE_IN_FRAMES;
        }
        ctx->level = cycle_pos < ykv_thinking_pcm_frames
            ? ykv_thinking_level_percent(ctx->levels, YKV_THINKING_LEVELS,
                                         cycle_pos, ykv_thinking_pcm_frames)
            : 0U;
        s_thinking_level = ctx->level;
    }
    if (result == ESP_OK && ctx->stop_requested) {
        /* Fade out from the current loop gain to silence; the common playback
         * teardown then pads the partial DMA block with silence. */
        const uint32_t fade_start_gain =
            ykv_thinking_gain_q16(elapsed, YKV_THINKING_FADE_IN_FRAMES);
        /* YKV_THINKING_FADE_OUT_FRAMES is a multiple of the 80-frame block
         * (25 blocks = 0.25 s), so every fade write advances by one block. */
        uint32_t fade_out_left = YKV_THINKING_FADE_OUT_FRAMES;
        uint32_t fade_out_elapsed = 0U;
        while (fade_out_left >= YKV_THINKING_BLOCK_SOURCE_FRAMES && result == ESP_OK) {
            const uint32_t gain = (uint32_t)(
                ((uint64_t)fade_start_gain *
                 ((uint64_t)YKV_THINKING_FADE_OUT_FRAMES - fade_out_elapsed)) /
                YKV_THINKING_FADE_OUT_FRAMES);
            const size_t bytes = ykv_thinking_render_beat(
                ykv_thinking_pcm, ykv_thinking_pcm_frames, cycle_pos,
                YKV_THINKING_EDGE_FRAMES, gain, ctx->block, sizeof(ctx->block));
            if (bytes == 0U) {
                result = ESP_ERR_INVALID_SIZE;
                break;
            }
            result = audio_playback_write(ctx->block, bytes);
            if (result != ESP_OK) break;
            cycle_pos = (cycle_pos + YKV_THINKING_BLOCK_SOURCE_FRAMES) % cycle;
            fade_out_elapsed += YKV_THINKING_BLOCK_SOURCE_FRAMES;
            fade_out_left -= YKV_THINKING_BLOCK_SOURCE_FRAMES;
        }
    }
    const esp_err_t finish = audio_playback_finish();
    if (result == ESP_OK) result = finish;
    const uint32_t ms = (uint32_t)((esp_timer_get_time() - start_us) / 1000);
    const unsigned stack = (unsigned)uxTaskGetStackHighWaterMark(NULL);
    uart_bridge_logf("THINK: ms=%u beats=%u stack=%u result=%d",
                     (unsigned)ms, (unsigned)beats, stack, (int)result);
    ctx->level = 0U;
    s_thinking_level = 0U;
    ctx->finished = true;
    s_thinking_active = false;
    vTaskDelete(NULL);
}

esp_err_t ykv_thinking_start(void)
{
    if (s_thinking_active) return ESP_ERR_INVALID_STATE;
    if (!audio_is_ready()) return ESP_ERR_INVALID_STATE;
    memset(&s_thinking, 0, sizeof(s_thinking));
    s_thinking.start_result = ESP_ERR_TIMEOUT;
    ykv_thinking_build_levels(ykv_thinking_pcm, ykv_thinking_pcm_frames,
                              s_thinking.levels, YKV_THINKING_LEVELS);
    const int64_t begin_us = esp_timer_get_time();
    s_thinking_active = true;
    s_thinking_level = 0U;
    if (xTaskCreate(thinking_task, "ykv_think", 3072, &s_thinking, 18, NULL) != pdPASS) {
        s_thinking_active = false;
        return ESP_ERR_NO_MEM;
    }
    /* Wait only for the playback session to be established (or to fail); the
     * prompt and the STT upload then run in parallel. */
    const int64_t deadline = begin_us + 2000000;
    while (!s_thinking.started && esp_timer_get_time() < deadline) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (!s_thinking.started) {
        s_thinking.stop_requested = true;
        return ESP_ERR_TIMEOUT;
    }
    if (s_thinking.start_result != ESP_OK) return s_thinking.start_result;
    uart_bridge_logf("THINK: start frames=%u cycle=%u setup_ms=%u",
                     (unsigned)ykv_thinking_pcm_frames,
                     (unsigned)ykv_thinking_cycle_frames(ykv_thinking_pcm_frames),
                     (unsigned)((esp_timer_get_time() - begin_us) / 1000));
    return ESP_OK;
}

void ykv_thinking_stop(void)
{
    if (!s_thinking_active && !s_thinking.started) return;
    s_thinking.stop_requested = true;
    /* Fade-out is 25 blocks of 10 ms; each I2S write has its own 100 ms
     * timeout, so this is bounded. Polled instead of using a semaphore so the
     * task can be the only owner of its own teardown. */
    const int64_t deadline = esp_timer_get_time() + 5000000;
    while (!s_thinking.finished && esp_timer_get_time() < deadline) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (!s_thinking.finished) {
        uart_bridge_logf("THINK: stop timeout");
    }
}

bool ykv_thinking_active(void)
{
    return s_thinking_active;
}

unsigned ykv_thinking_level(void)
{
    return s_thinking_active ? s_thinking_level : 0U;
}

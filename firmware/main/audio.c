#include "audio.h"

#include <math.h>
#include <string.h>
#include "board.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "uart_bridge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define AUDIO_BLOCK_BYTES 3840
#define AUDIO_FRAMES_PER_BLOCK 480
#define AUDIO_DMA_BLOCKS 4
#define AUDIO_STARTUP_DISCARD_BLOCKS 2
#define AUDIO_DRAIN_SILENCE_BLOCKS 3

static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static SemaphoreHandle_t s_lock;
static uint8_t *s_capture;
static uint32_t *s_capture_timestamps;
static uint8_t *s_tx_block;
static uint8_t *s_rx_discard;
static uint8_t *s_silence;
static bool s_raw_recorded;
static bool s_ready;
static bool s_rx_enabled;
static bool s_tx_enabled;
static bool s_amplifier_active;
static uint32_t s_amp_enable_count;
static uint32_t s_amp_disable_count;
static volatile uint32_t s_rx_dma_overflow_count;
static volatile uint32_t s_tx_dma_sent_count;
static volatile uint32_t s_tx_first_event_us;
static volatile uint32_t s_tx_first_silence_event_us;
static volatile uint32_t s_tx_last_event_us;
static volatile uint32_t s_tx_last_event_word;
static volatile uint32_t s_tx_silence_sent_count;
static volatile uint32_t s_tx_nonsilent_sent_count;
static volatile uint32_t s_tx_final_silence_sent_count;
static volatile uint32_t s_tx_end_marker_sent_count;
static volatile bool s_tx_observe_final_silence;
static volatile bool s_tx_software_writing;
static volatile uint32_t s_tx_first_queue_overflow_event;
static volatile uint32_t s_tx_first_queue_overflow_word;
static volatile uint8_t s_tx_stage;
static volatile uint32_t s_tx_all_queue_overflow_events;
static volatile uint32_t s_tx_queue_overflow_events;
static volatile uint32_t s_tone_rx_drain_errors;
static volatile bool s_tone_rx_stop;
static TaskHandle_t s_tone_rx_task;
static SemaphoreHandle_t s_tone_rx_command;
static SemaphoreHandle_t s_tone_rx_done;
static bool s_tone_worker_shutdown_failed;

/* Pad-level playback diagnostics: sample the I2S output pads and AMP_ENABLE
 * while TX is running so a silent speaker can be separated from silent data
 * (a pad stuck at one level never left the SoC). Software observation only;
 * it is neither an electrical measurement nor acoustic proof. */
static const gpio_num_t s_tx_diag_pins[3] = {
    YANKIVO_GPIO_BCLK, YANKIVO_GPIO_LRCLK, YANKIVO_GPIO_DOUT,
};
static uint32_t s_tx_pad_seen_high;
static uint32_t s_tx_pad_seen_low;
static bool s_amp_seen_high;
static bool s_amp_seen_low;
static uint32_t s_play_dma_start;
static uint32_t s_play_nonsilent_start;

static void sample_tx_pads(void)
{
    /* A few reads per pin per block so a fast BCLK/DOUT signal sampled with a
     * fixed CPU-clock phase still shows both levels over the session. */
    for (unsigned i = 0U; i < 3U; ++i) {
        for (unsigned n = 0U; n < 8U; ++n) {
            if (gpio_get_level(s_tx_diag_pins[i]) != 0) {
                s_tx_pad_seen_high |= 1UL << i;
            } else {
                s_tx_pad_seen_low |= 1UL << i;
            }
        }
    }
    if (gpio_get_level(YANKIVO_GPIO_AMP_ENABLE) != 0) s_amp_seen_high = true;
    else s_amp_seen_low = true;
}

/* DMA callbacks only update counters; no logging or allocation in ISR context. */
static bool IRAM_ATTR dma_received_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event,
                                   void *context)
{
    (void)handle;
    (void)event;
    (void)context;
    s_rx_dma_overflow_count++;
    return false;
}

static bool IRAM_ATTR dma_sent(i2s_chan_handle_t handle, i2s_event_data_t *event, void *context)
{
    (void)handle;
    (void)context;
    s_tx_dma_sent_count++;
    if (event != NULL) {
        s_tx_last_event_us = (uint32_t)esp_timer_get_time();
        const uint32_t *word = (const uint32_t *)event->dma_buf;
        s_tx_last_event_word = word != NULL ? word[0] : 0;
    }
    if (s_tx_dma_sent_count == 1) {
        /* Diagnostic timestamp only; this cannot identify an audible burst. */
        s_tx_first_event_us = (uint32_t)esp_timer_get_time();
    }
    if (event != NULL && event->dma_buf != NULL && event->size == AUDIO_BLOCK_BYTES) {
        const uint32_t *words = (const uint32_t *)event->dma_buf;
        bool silent = true;
        for (size_t i = 0; i < AUDIO_BLOCK_BYTES / sizeof(uint32_t); ++i) {
            if (words[i] != 0) {
                silent = false;
                break;
            }
        }
        if (silent) {
            if (s_tx_silence_sent_count == 0) {
                s_tx_first_silence_event_us = (uint32_t)esp_timer_get_time();
            }
            s_tx_silence_sent_count++;
            if (s_tx_observe_final_silence) {
                s_tx_final_silence_sent_count++;
            }
        } else {
            /* Non-zero PCM actually left the TX DMA engine. This is still a
             * software observation (not speaker/acoustic evidence), but it
             * separates "silence was transmitted" from "amp/speaker silent". */
            s_tx_nonsilent_sent_count++;
            if (words[0] == 0x01020304U && words[1] == 0x00000000U &&
                words[2] == 0x01020305U && words[3] == 0x00000000U) {
                bool marker = true;
                for (size_t i = 4; i < AUDIO_BLOCK_BYTES / sizeof(uint32_t); ++i) {
                    if (words[i] != 0) {
                        marker = false;
                        break;
                    }
                }
                if (marker) {
                    s_tx_end_marker_sent_count++;
                }
            }
        }
    }
    return false;
}

static bool IRAM_ATTR dma_send_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event,
                              void *context)
{
    (void)handle;
    (void)event;
    (void)context;
    /* After the last write, continuous silent DMA still fills msg_queue,
     * which only i2s_channel_write() drains. That idle pointer eviction is
     * not a PCM underrun. During active writes an event is a driver-health
     * indication, though it still does not prove physical underrun. */
    s_tx_all_queue_overflow_events++;
    if (s_tx_software_writing) {
        s_tx_queue_overflow_events++;
        if (s_tx_first_queue_overflow_event == 0) {
            s_tx_first_queue_overflow_event = s_tx_dma_sent_count;
            s_tx_first_queue_overflow_word = s_tx_last_event_word;
        }
    } else if (s_tx_first_queue_overflow_event == 0) {
        s_tx_first_queue_overflow_event = s_tx_dma_sent_count;
        s_tx_first_queue_overflow_word = s_tx_last_event_word;
    }
    return false;
}

static esp_err_t preload_all_silence(void)
{
    /* ESP32 full-duplex RX derives clocks from the paired TX channel. Preload
     * every DMA descriptor so a previous tone or marker cannot be replayed. */
    for (size_t block = 0; block < AUDIO_DMA_BLOCKS; ++block) {
        size_t loaded = 0;
        const esp_err_t err = i2s_channel_preload_data(s_tx, s_silence, AUDIO_BLOCK_BYTES, &loaded);
        if (err != ESP_OK) {
            return err;
        }
        if (loaded != AUDIO_BLOCK_BYTES) {
            return ESP_ERR_INVALID_SIZE;
        }
    }
    return ESP_OK;
}

static esp_err_t request_amplifier(bool enabled, bool track_calls)
{
    const esp_err_t err = board_set_amplifier(enabled);
    if (err == ESP_OK) {
        s_amplifier_active = enabled;
    } else if (enabled) {
        s_amplifier_active = false;
    }
    if (track_calls && err == ESP_OK) {
        if (enabled) {
            s_amp_enable_count++;
        } else {
            s_amp_disable_count++;
        }
    }
    return err;
}

static esp_err_t channels_disable(bool track_amp_call)
{
    const esp_err_t amp_err = request_amplifier(false, track_amp_call && s_amplifier_active);
    esp_err_t channel_err = ESP_OK;
    if (s_rx_enabled) {
        const esp_err_t err = i2s_channel_disable(s_rx);
        if (err == ESP_OK) {
            s_rx_enabled = false;
        } else {
            channel_err = err;
        }
    }
    if (s_tx_enabled) {
        const esp_err_t err = i2s_channel_disable(s_tx);
        if (err == ESP_OK) {
            s_tx_enabled = false;
        } else if (channel_err == ESP_OK) {
            channel_err = err;
        }
    }
    return amp_err == ESP_OK ? channel_err : amp_err;
}

esp_err_t audio_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    (void)board_set_amplifier(false);
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    /* The 192 KiB product/H1 capture arena is allocated lazily on first use
     * (legacy /api/turn path or an enabled H1 diagnostic). Normal STT/TTS
     * operation never needs it, so leaving it unallocated returns ~192 KiB to
     * the heap for the STT upload ring and the TTS playback ring. */
    s_capture = NULL;
    s_capture_timestamps = heap_caps_calloc(AUDIO_RAW_BLOCK_COUNT, sizeof(uint32_t),
                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_tx_block = heap_caps_calloc(1, AUDIO_RAW_BLOCK_BYTES,
                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_rx_discard = heap_caps_calloc(1, AUDIO_RAW_BLOCK_BYTES,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_silence = heap_caps_calloc(1, AUDIO_RAW_BLOCK_BYTES,
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    /* The 192 KiB capture arena may not fit beside the Wi-Fi/portal heap even
     * though the I2S playback path needs only the small block buffers. Keep
     * playback available when only the capture arena cannot be allocated. */
    if (s_capture_timestamps == NULL || s_tx_block == NULL ||
        s_rx_discard == NULL || s_silence == NULL) {
        request_amplifier(false, false);
        return ESP_ERR_NO_MEM;
    }
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    channel.dma_desc_num = AUDIO_DMA_BLOCKS;
    channel.dma_frame_num = AUDIO_FRAMES_PER_BLOCK;
    /* ESP-IDF v5.4.1 leaves completed descriptor contents linked for idle TX.
     * Keep callback-visible content for the lead-in/marker/tail observations,
     * then clear it so an idle descriptor cannot replay tone or repeat marker.
     * on_sent is an event-order observation, never an audible-output proof. */
    channel.auto_clear_after_cb = true;
    channel.auto_clear_before_cb = false;
    esp_err_t err = i2s_new_channel(&channel, &s_tx, &s_rx);
    if (err != ESP_OK) {
        request_amplifier(false, false);
        return err;
    }
    i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                       I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = YANKIVO_GPIO_BCLK,
            .ws = YANKIVO_GPIO_LRCLK,
            .dout = YANKIVO_GPIO_DOUT,
            .din = YANKIVO_GPIO_DIN,
        },
    };
    err = i2s_channel_init_std_mode(s_tx, &standard);
    if (err == ESP_OK) {
        err = i2s_channel_init_std_mode(s_rx, &standard);
    }
    if (err == ESP_OK) {
        const i2s_event_callbacks_t callbacks = {
            .on_recv_q_ovf = dma_received_overflow,
            .on_sent = dma_sent,
            .on_send_q_ovf = dma_send_overflow,
        };
        err = i2s_channel_register_event_callback(s_rx, &callbacks, NULL);
        if (err == ESP_OK) {
            err = i2s_channel_register_event_callback(s_tx, &callbacks, NULL);
        }
    }
    if (err == ESP_OK) {
        /* Keep the pad input buffers readable so sample_tx_pads() can observe
         * the driven output levels without changing the I2S output path. */
        (void)gpio_input_enable(YANKIVO_GPIO_BCLK);
        (void)gpio_input_enable(YANKIVO_GPIO_LRCLK);
        (void)gpio_input_enable(YANKIVO_GPIO_DOUT);
    }
    s_ready = err == ESP_OK;
    request_amplifier(false, false);
    return err;
}

/* Lazily allocate the single diagnostic/legacy product capture arena. Called
 * only from serialized contexts (boot turn_init, HTTP/serial diagnostic
 * handlers) when s_lock is not required to be held. */
static uint8_t *ensure_capture_arena(void)
{
    if (s_capture == NULL) {
        /* CPU-only diagnostic/legacy capture arena (192 KiB): PSRAM first so
         * the internal SRAM stays with the live DMA blocks and stacks. */
        s_capture = heap_caps_malloc(AUDIO_PRODUCT_ARENA_BYTES,
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_capture == NULL) {
            s_capture = heap_caps_malloc(AUDIO_PRODUCT_ARENA_BYTES,
                                         MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
        if (s_capture == NULL) {
            uart_bridge_logf("Audio capture arena unavailable; I2S playback remains available");
        }
    }
    return s_capture;
}

const uint8_t *audio_raw_capture_buffer(void)
{
    return ensure_capture_arena();
}

const uint32_t *audio_raw_capture_timestamps(void)
{
    return s_capture_timestamps;
}

size_t audio_raw_capture_block_count(void)
{
    return AUDIO_RAW_BLOCK_COUNT;
}

static esp_err_t read_block(uint8_t *block)
{
    size_t received = 0;
    const esp_err_t err = i2s_channel_read(s_rx, block, AUDIO_RAW_BLOCK_BYTES,
                                           &received, pdMS_TO_TICKS(100));
    if (err != ESP_OK || received != AUDIO_RAW_BLOCK_BYTES) {
        uart_bridge_logf("H1-RX: read error=%d bytes=%u", (int)err, (unsigned)received);
    }
    if (err == ESP_OK && received != AUDIO_RAW_BLOCK_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    return err;
}

esp_err_t audio_capture_raw(size_t *completed_blocks)
{
    if (completed_blocks == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_raw_recorded = false;
    *completed_blocks = 0;
    if (s_tone_worker_shutdown_failed) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_ready || ensure_capture_arena() == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = channels_disable(false);
    if (err == ESP_OK) {
        err = preload_all_silence();
    }
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
        uart_bridge_logf("H1-CAPTURE: TX enable error=%d", (int)err);
    }
    if (err == ESP_OK) {
        s_tx_enabled = true;
        /* The amplifier remains low; TX is the required clock partner and its
         * preloaded DMA contents remain zero, not a playback operation. */
        err = i2s_channel_enable(s_rx);
        uart_bridge_logf("H1-CAPTURE: RX enable error=%d", (int)err);
    }
    if (err == ESP_OK) {
        s_rx_enabled = true;
        // Discard startup samples before the bounded evidence interval.
        for (size_t discard = 0; discard < AUDIO_STARTUP_DISCARD_BLOCKS && err == ESP_OK;
             ++discard) {
            err = read_block(s_tx_block);
        }
        for (size_t block = 0; block < AUDIO_RAW_BLOCK_COUNT && err == ESP_OK; ++block) {
            err = read_block(s_capture + block * AUDIO_RAW_BLOCK_BYTES);
            // Device time immediately after each actual buffer acquisition;
            // this is never a future block's timestamp and never UART timing.
            s_capture_timestamps[block] = (uint32_t)(esp_timer_get_time() / 1000);
            if (err == ESP_OK) {
                *completed_blocks = block + 1;
            }
        }
    }
    const esp_err_t disable_err = channels_disable(false);
    if (err == ESP_OK) {
        err = disable_err;
    }
    s_raw_recorded = err == ESP_OK && *completed_blocks == AUDIO_RAW_BLOCK_COUNT;
    xSemaphoreGive(s_lock);
    return err;
}

static void next_tone_block(double *phase)
{
    const double phase_delta = 2.0 * 3.14159265358979323846 * 1000.0 / 48000.0;
    int32_t *stereo = (int32_t *)s_tx_block;
    const uint32_t marker[] = {0x01020304U, 0, 0x01020305U, 0};
    for (size_t sample = 0; sample < AUDIO_FRAMES_PER_BLOCK; ++sample) {
        const int32_t value = (int32_t)(sin(*phase) * 0.2 * 2147483647.0);
        stereo[2 * sample] = value;
        stereo[2 * sample + 1] = value;
        *phase += phase_delta;
        if (*phase >= 2.0 * 3.14159265358979323846) {
            *phase -= 2.0 * 3.14159265358979323846;
        }
        if (sample == 1 && memcmp(stereo, marker, sizeof(marker)) == 0) {
            /* Preserve a pure sine while ruling out a full end-marker collision. */
            stereo[2 * sample] = (int32_t)0x01020306U;
            stereo[2 * sample + 1] = stereo[2 * sample];
        }
    }
}

static esp_err_t write_block(const uint8_t *block, audio_tone_report_t *report)
{
    size_t written = 0;
    ++report->attempted_writes;
    const int64_t started = esp_timer_get_time();
    esp_err_t err = i2s_channel_write(s_tx, block, AUDIO_BLOCK_BYTES, &written,
                                      pdMS_TO_TICKS(100));
    const int64_t completed = esp_timer_get_time();
    /* A returned write is not an accepted DMA transfer when the source had to
     * wait for a descriptor. The corresponding first event is distinct. */
    if (report->attempted_writes <= 2) {
        uart_bridge_logf("H1-TX: write=%u wait_us=%u all_dma=%u silence_dma=%u first_us=%u",
                         (unsigned)report->attempted_writes,
                         (unsigned)(completed - started),
                         (unsigned)s_tx_dma_sent_count,
                         (unsigned)s_tx_silence_sent_count,
                         (unsigned)s_tx_first_event_us);
    }
    if (report->attempted_writes <= 8 && !report->lead_in_tx_complete) {
        uart_bridge_logf("H1-LEADIN: write=%u wait_us=%u all_dma=%u silence_dma=%u first_silence_us=%u",
                         (unsigned)report->attempted_writes,
                         (unsigned)(completed - started),
                         (unsigned)s_tx_dma_sent_count,
                         (unsigned)s_tx_silence_sent_count,
                         (unsigned)s_tx_first_silence_event_us);
    }
    if (err == ESP_OK && written != AUDIO_BLOCK_BYTES) {
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err != ESP_OK) {
        report->last_write_error = (uint32_t)err;
        ++report->write_failures;
        return err;
    }
    ++report->completed_writes;
    report->bytes_written += (uint32_t)written;
    return ESP_OK;
}

static volatile bool s_tone_read_started;
static volatile uint32_t s_tone_read_count;
static volatile uint32_t s_tone_read_total_us;
static volatile uint32_t s_tone_read_max_us;
static volatile uint32_t s_tone_last_read_error;

static esp_err_t write_sequenced_block(const uint8_t *block, audio_tone_report_t *report)
{
    /* i2s_channel_write() copies into a descriptor returned by msg_queue.
     * Its own bounded wait protects the source and pacing; a second on_sent
     * wait would leave queue entries unread and cause software q-ovf events. */
    return write_block(block, report);
}

static esp_err_t write_dma_idle_block(audio_tone_report_t *report)
{
    return write_block(s_silence, report);
}

static void tone_rx_discard_task(void *argument)
{
    (void)argument;
    while (xSemaphoreTake(s_tone_rx_command, portMAX_DELAY) == pdTRUE) {
        /* Set before the command is published; cleanup observes this even if
         * the first physical RX read has not completed yet. */
        s_tone_read_started = true;
        esp_err_t err = ESP_OK;
        while (!s_tone_rx_stop && err == ESP_OK) {
            size_t received = 0;
            s_tone_read_started = true;
            const int64_t read_start = esp_timer_get_time();
            err = i2s_channel_read(s_rx, s_rx_discard, AUDIO_BLOCK_BYTES,
                                   &received, pdMS_TO_TICKS(100));
            const uint32_t elapsed = (uint32_t)(esp_timer_get_time() - read_start);
            s_tone_read_count++;
            s_tone_read_total_us += elapsed;
            if (elapsed > s_tone_read_max_us) {
                s_tone_read_max_us = elapsed;
            }
            s_tone_last_read_error = (uint32_t)err;
            if (!s_tone_rx_stop && (err != ESP_OK || received != AUDIO_BLOCK_BYTES)) {
                /* Do not mask an earlier device-operation failure during cleanup. */
            ++s_tone_rx_drain_errors;
            }
            /* A full descriptor arrives every 10 ms on a synchronous bus. This
             * high-priority consumer must still yield to the UART task and
             * lower-priority cleanup work instead of continuously occupying
             * CPU0. The read timeout remains bounded above; do not disable WDT. */
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        /* This persistent task is never forcibly deleted. It returns to its
         * command semaphore after the paired channels have been stopped. */
        xSemaphoreGive(s_tone_rx_done);
    }
}

static bool wait_dma_sent(volatile uint32_t *counter, uint32_t before, uint32_t count)
{
    const int64_t deadline = esp_timer_get_time() + 500000;
    while (*counter - before < count && esp_timer_get_time() < deadline) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return *counter - before >= count;
}

esp_err_t audio_play_tone(uint32_t duration_ms, bool enable_amplifier,
                          audio_tone_report_t *report)
{
    if (report == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(report, 0, sizeof(*report));
    if (duration_ms == 0 || duration_ms > 3000 || !s_ready) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_tone_worker_shutdown_failed) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = channels_disable(false);
    s_amp_enable_count = 0;
    s_amp_disable_count = 0;
    s_tx_dma_sent_count = 0;
    s_tx_first_event_us = 0;
    s_tx_first_silence_event_us = 0;
    s_tx_last_event_us = 0;
    s_tx_last_event_word = 0;
    s_tx_first_queue_overflow_event = 0;
    s_tx_first_queue_overflow_word = 0;
    s_tx_stage = 0;
    s_tx_all_queue_overflow_events = 0;
    s_tx_silence_sent_count = 0;
    s_tx_final_silence_sent_count = 0;
    s_tx_end_marker_sent_count = 0;
    s_tx_observe_final_silence = false;
    s_tx_software_writing = false;
    s_tx_queue_overflow_events = 0;
    double phase = 0.0;

    err = err == ESP_OK ? preload_all_silence() : err;
    report->preload_result = (uint32_t)err;
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
    }
    if (err == ESP_OK) {
        s_tx_enabled = true;
        /* TX supplies clocks; the paired RX worker only releases incoming
         * data. None of these discarded samples are captured or played. */
        err = i2s_channel_enable(s_rx);
    }
    if (err == ESP_OK) {
        s_rx_enabled = true;
        s_tone_rx_drain_errors = 0;
        s_tone_rx_stop = false;
        s_tone_worker_shutdown_failed = false;
        if (s_tone_rx_task == NULL) {
            s_tone_rx_command = xSemaphoreCreateBinary();
            s_tone_rx_done = xSemaphoreCreateBinary();
            if (s_tone_rx_command == NULL || s_tone_rx_done == NULL) {
                err = ESP_ERR_NO_MEM;
            } else if (xTaskCreate(tone_rx_discard_task, "h1_rx_discard", 3072, NULL, 20,
                                   &s_tone_rx_task) != pdPASS) {
                err = ESP_ERR_NO_MEM;
            }
        }
        if (err == ESP_OK && s_tone_rx_command != NULL && s_tone_rx_done != NULL) {
            s_tone_read_started = false;
            s_tone_read_count = 0;
            s_tone_read_total_us = 0;
            s_tone_read_max_us = 0;
            s_tone_last_read_error = 0;
            xSemaphoreGive(s_tone_rx_command);
            const int64_t deadline = esp_timer_get_time() + 150000;
            while (!s_tone_read_started && esp_timer_get_time() < deadline) {
                vTaskDelay(pdMS_TO_TICKS(1));
            }
            if (!s_tone_read_started) {
                err = ESP_ERR_TIMEOUT;
            }
        }
    }
    if (err == ESP_OK && s_tx_silence_sent_count == 0) {
        /* Scheduling at the clock-domain transition is not a driver error.
         * Retain an independent bounded wait for the first silent DMA block. */
        const int64_t deadline = esp_timer_get_time() + 500000;
        while (s_tx_silence_sent_count == 0 && esp_timer_get_time() < deadline) {
            if (s_tone_rx_drain_errors != 0) {
                err = ESP_ERR_TIMEOUT;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        if (err == ESP_OK && s_tx_silence_sent_count == 0) {
            err = ESP_ERR_TIMEOUT;
        }
    }
    report->lead_in_tx_complete = s_tx_silence_sent_count > 0 ? 1 : 0;
    s_tx_stage = 2;
    if (err == ESP_OK) {
        const int64_t amp_ready = esp_timer_get_time() + 5000;
        /* Start with five milliseconds; TX write pacing may extend it to ten. */
        while (esp_timer_get_time() < amp_ready) {
            err = write_dma_idle_block(report);
            if (err != ESP_OK) {
                break;
            }
        }
    }
    if (err == ESP_OK) {
        const uint32_t before_amp = s_amp_enable_count;
        const int64_t before_amp_us = esp_timer_get_time();
        err = enable_amplifier ? request_amplifier(true, true)
                               : request_amplifier(false, false);
        if (err == ESP_OK) {
            s_tx_software_writing = true;
            s_tx_stage = 3;
        }
        if (err != ESP_OK) {
            uart_bridge_logf("H1-AMP: enable error=%u calls_before=%u calls_after=%u elapsed_us=%u",
                             (unsigned)err, (unsigned)before_amp, (unsigned)s_amp_enable_count,
                             (unsigned)(esp_timer_get_time() - before_amp_us));
        }
        if (err == ESP_OK) {
            const int64_t end_us = esp_timer_get_time() + (int64_t)duration_ms * 1000;
            while (err == ESP_OK && esp_timer_get_time() < end_us) {
                next_tone_block(&phase);
                err = write_sequenced_block(s_tx_block, report);
            }
        }
    }

    /* A readback or worker failure invalidates the software tone result. Do
     * not subsequently hide it behind a full drain wait on an error path. */
    if (err == ESP_OK && s_tone_rx_drain_errors != 0) {
        err = ESP_ERR_INVALID_STATE;
    }

    /* A distinct, low-level end marker separates prior tone/silence events
     * from the final tail without inventing DMA descriptor identities. Every
     * explicit marker/tail write remains inside the driver-health window. */
    s_tx_stage = 4;
    if (err == ESP_OK && s_tx_enabled) {
        uint32_t *marker = (uint32_t *)s_tx_block;
        marker[0] = 0x01020304U;
        marker[1] = 0;
        marker[2] = 0x01020305U;
        marker[3] = 0;
        memset(marker + 4, 0, AUDIO_BLOCK_BYTES - 4 * sizeof(uint32_t));
        s_tx_end_marker_sent_count = 0;
        err = write_sequenced_block(s_tx_block, report);
    }

    /* ESP-IDF v5.4.1 creates the TX pointer queue with desc_num - 1 slots.
     * i2s_channel_write() is its only consumer. In particular, polling
     * on_sent before writing the tail fills that queue and causes an active
     * on_send_q_ovf while the software-writing flag is still true. Submit all
     * three tail blocks to the paced writer first, keeping its bounded waits.
     * Then close the active-write window before any polling-only DMA wait.
     * This does not change the counter, wire report or acceptance threshold. */
    s_tx_final_silence_sent_count = 0;
    for (size_t i = 0; i < AUDIO_DRAIN_SILENCE_BLOCKS && err == ESP_OK && s_tx_enabled; ++i) {
        err = write_sequenced_block(s_silence, report);
    }
    /* Later zero repeats keep DMA non-empty but are intentionally not new
     * i2s_channel_write() calls. Idle pointer eviction is not active writing. */
    s_tx_software_writing = false;

    /* Keep observing throughout the bounded wait: on_sent arrives after a
     * successful write and is not itself an audible or electrical proof. */
    if (err == ESP_OK &&
        !wait_dma_sent(&s_tx_end_marker_sent_count, 0, 1)) {
        report->dma_drain_complete = 0;
        report->drain_wait_error = ESP_ERR_TIMEOUT;
        err = ESP_ERR_TIMEOUT;
        s_tx_observe_final_silence = false;
        goto tone_cleanup;
    }
    s_tx_final_silence_sent_count = 0;
    if (err == ESP_OK && s_tx_end_marker_sent_count == 1) {
        s_tx_observe_final_silence = true;
    }
    if (err == ESP_OK && s_tx_end_marker_sent_count != 1) {
        report->drain_wait_error = ESP_ERR_INVALID_SIZE;
        err = ESP_ERR_INVALID_SIZE;
        s_tx_observe_final_silence = false;
    }
    if (err == ESP_OK && s_tx_enabled &&
        !wait_dma_sent(&s_tx_final_silence_sent_count, 0,
                       AUDIO_DRAIN_SILENCE_BLOCKS)) {
        report->drain_wait_error = ESP_ERR_TIMEOUT;
        err = ESP_ERR_TIMEOUT;
    }
    s_tx_observe_final_silence = false;

tone_cleanup:;
    /* Disable the amplifier and stop active driver operations before asking
     * the worker to exit. Never delete a task while it owns a driver lock. */
    const esp_err_t disable_err = channels_disable(true);
    s_tone_rx_stop = true;
    if (s_tone_rx_task == NULL || s_tone_rx_done == NULL ||
        xSemaphoreTake(s_tone_rx_done, pdMS_TO_TICKS(250)) != pdTRUE) {
        /* The worker stays alive; no semaphore or handle is freed underneath
         * it. All later audio commands are refused after this failure. */
        s_tone_worker_shutdown_failed = true;
        ++s_tone_rx_drain_errors;
        if (err == ESP_OK) {
            err = ESP_ERR_TIMEOUT;
        }
    }
    report->dma_sent_count = s_tx_final_silence_sent_count;
    report->dma_drain_complete =
            report->drain_wait_error == 0 &&
            report->dma_sent_count == AUDIO_DRAIN_SILENCE_BLOCKS ? 1 : 0;
    if (err == ESP_OK && disable_err != ESP_OK) {
        err = disable_err;
    }
    if (err != ESP_OK) {
        uart_bridge_logf("H1-TONE: operation error=%d disable error=%d RX drain errors=%u all DMA=%u silence DMA=%u first event us=%u first silence us=%u",
                         (int)err, (int)disable_err, (unsigned)s_tone_rx_drain_errors,
                         (unsigned)s_tx_dma_sent_count, (unsigned)s_tx_silence_sent_count,
                         (unsigned)s_tx_first_event_us, (unsigned)s_tx_first_silence_event_us);
        uart_bridge_logf("H1-TX-LAST: us=%u word=%08lx; RX calls=%u max_wait_us=%u started=%u last_error=%u",
                         (unsigned)s_tx_last_event_us, (unsigned long)s_tx_last_event_word,
                         (unsigned)s_tone_read_count, (unsigned)s_tone_read_max_us,
                         (unsigned)s_tone_read_started, (unsigned)s_tone_last_read_error);
    }
    report->amp_enable_count = s_amp_enable_count;
    report->amp_disable_count = s_amp_disable_count;
    if (s_tone_worker_shutdown_failed || s_tone_rx_drain_errors != 0 ||
        s_tx_end_marker_sent_count != 1) {
        report->dma_drain_complete = 0;
        if (err == ESP_OK) {
            err = ESP_ERR_TIMEOUT;
        }
    }
    report->amp_still_enabled = board_amplifier_requested() || s_amplifier_active ? 1 : 0;
    uart_bridge_logf("H1-QOVF: active_count=%u all_count=%u first_event=%u stage=%u last_word=%08lx all_dma=%u marker=%u final_zeros=%u",
                     (unsigned)s_tx_queue_overflow_events,
                     (unsigned)s_tx_all_queue_overflow_events,
                     (unsigned)s_tx_first_queue_overflow_event, (unsigned)s_tx_stage,
                     (unsigned long)s_tx_first_queue_overflow_word,
                     (unsigned)s_tx_dma_sent_count, (unsigned)s_tx_end_marker_sent_count,
                     (unsigned)s_tx_final_silence_sent_count);
    report->rx_was_enabled_at_end = s_rx_enabled ? 1 : 0;
    report->tx_queue_overflow_events = s_tx_queue_overflow_events;
    report->amplifier_error = (uint32_t)board_amplifier_error();
    xSemaphoreGive(s_lock);
    report->operation_result = err;
    return err;
}

bool audio_is_ready(void)
{
    return s_ready;
}

bool audio_is_tx_enabled(void)
{
    return s_tx_enabled;
}

static esp_err_t read_long_block(uint8_t *destination)
{
    size_t received = 0;
    const esp_err_t err = i2s_channel_read(s_rx, destination, AUDIO_BLOCK_BYTES,
                                           &received, pdMS_TO_TICKS(100));
    if (err != ESP_OK || received != AUDIO_BLOCK_BYTES) {
        return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
    }
    return ESP_OK;
}

esp_err_t audio_capture_stream(audio_long_capture_report_t *report)
{
    /* Work within UART capacity: unfiltered every-third-frame S32>>16
     * stereo at nominal 16 kHz, not lossless full-rate acquisition.
     * No accepted alignment, normalized DSP, product service, or physical
     * microphone mapping is implied by this measurement. */
    if (report == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(report, 0, sizeof *report);
    if (s_tone_worker_shutdown_failed || !s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = channels_disable(false);
    const uint32_t overflow_start = s_rx_dma_overflow_count;
    if (err == ESP_OK) {
        err = preload_all_silence();
    }
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
    }
    if (err == ESP_OK) {
        s_tx_enabled = true;
        err = i2s_channel_enable(s_rx);
    }
    if (err == ESP_OK) {
        s_rx_enabled = true;
    }
    for (size_t index = 0; index < AUDIO_STARTUP_DISCARD_BLOCKS && err == ESP_OK; ++index) {
        err = read_long_block(s_rx_discard);
    }
    const int64_t started = esp_timer_get_time();
    for (uint32_t index = 0; index < AUDIO_LONG_RECORDS && err == ESP_OK; ++index) {
        uint8_t output[AUDIO_LONG_RECORD_BYTES];
        err = read_long_block(s_rx_discard);
        if (err != ESP_OK) {
            break;
        }
        const uint32_t *source = (const uint32_t *)s_rx_discard;
        /* Unfiltered every-third-frame S32>>16 diagnostic view. For 480-frame
         * input, the chosen frames occupy 1.28 kB, below one DMA block. */
        for (size_t frame = 0; frame < AUDIO_LONG_RECORD_FRAMES; ++frame) {
            for (size_t slot = 0; slot < 2; ++slot) {
                const uint32_t word = source[2 * (3 * frame) + slot] >> 16;
                output[4 * frame + 2 * slot] = (uint8_t)word;
                output[4 * frame + 2 * slot + 1] = (uint8_t)(word >> 8);
            }
        }
        if (!uart_bridge_send_samples(index, (uint32_t)(esp_timer_get_time() / 1000),
                                      output, sizeof output)) {
            err = ESP_FAIL;
            break;
        }
        ++report->acquired_count;
    }
    const int64_t elapsed = esp_timer_get_time() - started;
    report->capture_ms = (uint32_t)((elapsed + 999) / 1000);
    report->rx_queue_overflow_events = s_rx_dma_overflow_count - overflow_start;
    const esp_err_t disable_err = channels_disable(false);
    if (err == ESP_OK) {
        err = disable_err;
    }
    if ((report->rx_queue_overflow_events != 0 || report->acquired_count != AUDIO_LONG_RECORDS) &&
        err == ESP_OK) {
        err = ESP_ERR_INVALID_STATE;
    }
    xSemaphoreGive(s_lock);
    return err;
}

uint8_t *audio_product_capture_arena(void)
{
    return ensure_capture_arena();
}

size_t audio_product_capture_arena_size(void)
{
    return AUDIO_PRODUCT_ARENA_BYTES;
}

const uint8_t *audio_long_buffer(void)
{
    return ensure_capture_arena();
}

esp_err_t audio_sequence(uint32_t slot, audio_sequence_report_t *report)
{
    /* One command: 1 s 1 kHz tone with amplifier, amplifier off while a
     * 5 s simultaneous stereo decimated record is taken, then one bounded
     * replay of the selected diagnostic slot. No live mic-to-speaker path. */
    if (report == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(report, 0, sizeof *report);
    if (slot > 1 || !s_ready || ensure_capture_arena() == NULL ||
        s_tone_worker_shutdown_failed) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = audio_play_tone(AUDIO_SEQUENCE_TONE_SECONDS * 1000, true,
                                    &report->tone);
    report->amplifier_enable_calls = report->tone.amp_enable_count;
    report->amplifier_disable_calls = report->tone.amp_disable_count;
    if (err != ESP_OK) {
        report->operation_result = err;
        (void)channels_disable(false);
        report->inactive_after_replay =
                (!s_amplifier_active && !board_amplifier_requested() && !s_tx_enabled) ? 1 : 0;
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t rx_start = s_rx_dma_overflow_count;
    const uint32_t tx_overflow_start = s_tx_queue_overflow_events;
    err = channels_disable(false);
    if (err == ESP_OK) {
        err = preload_all_silence();
    }
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
    }
    if (err == ESP_OK) {
        s_tx_enabled = true;
        err = i2s_channel_enable(s_rx);
    }
    if (err == ESP_OK) {
        s_rx_enabled = true;
    }
    for (size_t index = 0; index < AUDIO_STARTUP_DISCARD_BLOCKS && err == ESP_OK; ++index) {
        err = read_long_block(s_rx_discard);
    }
    uart_bridge_logf("H1-SEQ: tone done; speak now for five seconds");
    const int64_t capture_start = esp_timer_get_time();
    const uint32_t blocks = AUDIO_SEQUENCE_BLOCKS;
    uint32_t captured = 0;
    for (uint32_t block = 0; block < blocks && err == ESP_OK; ++block) {
        err = read_long_block(s_rx_discard);
        if (err != ESP_OK) {
            break;
        }
        const uint32_t *source = (const uint32_t *)s_rx_discard;
        uint8_t *destination = s_capture + block * AUDIO_SEQUENCE_BLOCK_BYTES;
        for (size_t sample = 0; sample < AUDIO_SEQUENCE_BLOCK_SAMPLES; ++sample) {
            for (size_t source_slot = 0; source_slot < 2; ++source_slot) {
                const uint32_t word = source[2 * (AUDIO_SEQUENCE_DECIMATION * sample) +
                                             source_slot] >> 16;
                const size_t destination_sample = 2 * sample + source_slot;
                destination[2 * destination_sample] = (uint8_t)word;
                destination[2 * destination_sample + 1] = (uint8_t)(word >> 8);
            }
        }
        /* Keep TX DMA fed with silence during the recording window. */
        s_tx_software_writing = true;
        size_t written = 0;
        err = i2s_channel_write(s_tx, s_silence, AUDIO_BLOCK_BYTES, &written,
                                pdMS_TO_TICKS(100));
        s_tx_software_writing = false;
        if (err == ESP_OK && written != AUDIO_BLOCK_BYTES) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err == ESP_OK) {
            ++captured;
        }
    }
    report->capture_ms = (uint32_t)((esp_timer_get_time() - capture_start + 999) / 1000);
    report->capture_samples = captured * AUDIO_SEQUENCE_BLOCK_SAMPLES;
    report->capture_rx_overflow_events = s_rx_dma_overflow_count - rx_start;
    if (err == ESP_OK && captured != blocks) {
        err = ESP_ERR_INVALID_SIZE;
    }
    uart_bridge_logf("H1-SEQ: capture done; record=5s; replay begins now");
    if (err == ESP_OK) {
        err = request_amplifier(true, false);
    }
    uint32_t replayed = 0;
    for (uint32_t block = 0; block < blocks && err == ESP_OK; ++block) {
        err = read_long_block(s_rx_discard);
        if (err != ESP_OK) {
            break;
        }
        const int16_t *source = (const int16_t *)(s_capture + block * AUDIO_SEQUENCE_BLOCK_BYTES);
        uint32_t *output = (uint32_t *)s_tx_block;
        for (size_t sample = 0; sample < AUDIO_SEQUENCE_BLOCK_SAMPLES; ++sample) {
            const uint32_t word = (uint32_t)((int32_t)source[2 * sample + slot] << 16);
            for (size_t repeat = 0; repeat < AUDIO_SEQUENCE_DECIMATION; ++repeat) {
                const size_t frame = AUDIO_SEQUENCE_DECIMATION * sample + repeat;
                output[2 * frame] = word;
                output[2 * frame + 1] = word;
            }
        }
        s_tx_software_writing = true;
        size_t written = 0;
        err = i2s_channel_write(s_tx, s_tx_block, AUDIO_BLOCK_BYTES, &written,
                                pdMS_TO_TICKS(100));
        s_tx_software_writing = false;
        if (err == ESP_OK && written != AUDIO_BLOCK_BYTES) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err == ESP_OK) {
            ++replayed;
        }
    }
    for (size_t index = 0; index < AUDIO_DRAIN_SILENCE_BLOCKS && err == ESP_OK; ++index) {
        err = read_long_block(s_rx_discard);
        if (err == ESP_OK) {
            s_tx_software_writing = true;
            size_t written = 0;
            err = i2s_channel_write(s_tx, s_silence, AUDIO_BLOCK_BYTES, &written,
                                    pdMS_TO_TICKS(100));
            s_tx_software_writing = false;
            if (err == ESP_OK && written != AUDIO_BLOCK_BYTES) {
                err = ESP_ERR_INVALID_SIZE;
            }
        }
    }
    report->replay_blocks = replayed;
    report->replay_rx_overflow_events = s_rx_dma_overflow_count - rx_start -
                                        report->capture_rx_overflow_events;
    report->active_tx_queue_overflow_events = s_tx_queue_overflow_events - tx_overflow_start;
    const esp_err_t disable_err = channels_disable(false);
    if (err == ESP_OK) {
        err = disable_err;
    }
    report->inactive_after_replay =
            (!s_amplifier_active && !board_amplifier_requested() && !s_tx_enabled) ? 1 : 0;
    if (err == ESP_OK && (replayed != blocks ||
                          report->capture_rx_overflow_events != 0 ||
                          report->replay_rx_overflow_events != 0 ||
                          report->amplifier_enable_calls != 1 ||
                          report->amplifier_disable_calls != 1 ||
                          !report->inactive_after_replay ||
                          board_amplifier_error() != ESP_OK)) {
        err = ESP_ERR_INVALID_STATE;
    }
    uart_bridge_logf("H1-SEQ: end captured=%u samples=%u capture_ms=%u replay=%u rx_qovf=%u tx_active_qovf=%u amp_after=%u err=%d",
                     (unsigned)captured, (unsigned)report->capture_samples,
                     (unsigned)report->capture_ms, (unsigned)replayed,
                     (unsigned)report->capture_rx_overflow_events,
                     (unsigned)report->active_tx_queue_overflow_events,
                     (unsigned)report->inactive_after_replay, (int)err);
    report->operation_result = err;
    xSemaphoreGive(s_lock);
    return err;
}

#if 0
/* Disabled after the operator observed strong acoustic feedback. Kept local
 * only as source history; the UART command refuses live echo unconditionally. */
esp_err_t audio_echo(uint32_t slot, uint32_t duration_ms)
{
    /* Direct diagnostic loopback, no interpretation, normalization or mapping.
     * Raw literal words from one neutral input slot feed both output slots. */
    if (slot > 1 || duration_ms == 0 || duration_ms > 1000 || !s_ready ||
        s_tone_worker_shutdown_failed) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const esp_err_t old_disable_err = channels_disable(false);
    uint32_t reads = 0, writes = 0, rx_overflow = 0;
    const uint32_t rx_before = s_rx_dma_overflow_count;
    const uint32_t tx_before = s_tx_dma_sent_count;
    esp_err_t err = old_disable_err == ESP_OK ? preload_all_silence() : old_disable_err;
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
    }
    if (err == ESP_OK) {
        s_tx_enabled = true;
        err = i2s_channel_enable(s_rx);
    }
    if (err == ESP_OK) {
        s_rx_enabled = true;
        s_tx_observe_final_silence = false;
        s_tx_final_silence_sent_count = 0;
    }
    if (err == ESP_OK) {
        err = read_long_block(s_rx_discard);
    }
    if (err == ESP_OK) {
        err = read_long_block(s_rx_discard);
    }
    if (err == ESP_OK) {
        err = request_amplifier(true, false);
    }
    const int64_t deadline = esp_timer_get_time() + duration_ms * 1000;
    uart_bridge_logf("H1-ECHO: now slot=%u duration_ms=%u gain=1 raw_copy=1",
                     (unsigned)slot, (unsigned)duration_ms);
    while (err == ESP_OK && esp_timer_get_time() < deadline) {
        size_t received = 0, written = 0;
        err = i2s_channel_read(s_rx, s_rx_discard, AUDIO_BLOCK_BYTES,
                               &received, pdMS_TO_TICKS(100));
        if (err == ESP_OK && received != AUDIO_BLOCK_BYTES) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err == ESP_OK) {
            ++reads;
            const uint32_t *input = (const uint32_t *)s_rx_discard;
            uint32_t *output = (uint32_t *)s_tx_block;
            for (size_t frame = 0; frame < AUDIO_FRAMES_PER_BLOCK; ++frame) {
                output[2 * frame] = input[2 * frame + slot];
                output[2 * frame + 1] = input[2 * frame + slot];
            }
            s_tx_software_writing = true;
            err = i2s_channel_write(s_tx, s_tx_block, AUDIO_BLOCK_BYTES, &written, 0);
            s_tx_software_writing = false;
            if (err != ESP_OK || written != AUDIO_BLOCK_BYTES) {
                if (err == ESP_OK) {
                    err = ESP_ERR_INVALID_SIZE;
                }
                break;
            }
            ++writes;
        }
    }
    rx_overflow = s_rx_dma_overflow_count - rx_before;
    const esp_err_t disable_err = channels_disable(false);
    if (err == ESP_OK) {
        err = disable_err;
    }
    uart_bridge_logf("H1-ECHO: end slot=%u reads=%u writes=%u tx_dma=%u rx_qovf=%u tx_active_qovf=%u amp=%u err=%d",
                     (unsigned)slot, (unsigned)reads, (unsigned)writes,
                     (unsigned)(s_tx_dma_sent_count - tx_before), (unsigned)rx_overflow,
                     (unsigned)s_tx_queue_overflow_events,
                     (unsigned)s_amplifier_active, (int)err);
    xSemaphoreGive(s_lock);
    return err;
}
#endif
#include "audio_product.c"

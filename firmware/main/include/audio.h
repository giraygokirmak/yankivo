#ifndef YANKIVO_AUDIO_H
#define YANKIVO_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "audio_afe.h"

#define AUDIO_RAW_BLOCK_BYTES 3840
#define AUDIO_RAW_BLOCK_COUNT 10
#define AUDIO_LONG_RECORDS 100
#define AUDIO_LONG_RECORD_FRAMES 160
#define AUDIO_LONG_RECORD_BYTES 640
#define AUDIO_SEQUENCE_INPUT_RATE 48000
#define AUDIO_SEQUENCE_DECIMATION 6
#define AUDIO_SEQUENCE_RATE (AUDIO_SEQUENCE_INPUT_RATE / AUDIO_SEQUENCE_DECIMATION)
#define AUDIO_SEQUENCE_SECONDS 5
#define AUDIO_SEQUENCE_TONE_SECONDS 1
#define AUDIO_SEQUENCE_BLOCK_SAMPLES (480 / AUDIO_SEQUENCE_DECIMATION)
#define AUDIO_SEQUENCE_BLOCK_BYTES (AUDIO_SEQUENCE_BLOCK_SAMPLES * 2U * 2U)
#define AUDIO_SEQUENCE_BLOCKS (AUDIO_SEQUENCE_SECONDS * AUDIO_SEQUENCE_RATE / \
                               AUDIO_SEQUENCE_BLOCK_SAMPLES)
#define AUDIO_SEQUENCE_BYTES (AUDIO_SEQUENCE_BLOCKS * AUDIO_SEQUENCE_BLOCK_BYTES)
_Static_assert(AUDIO_SEQUENCE_BYTES >= AUDIO_RAW_BLOCK_COUNT * AUDIO_RAW_BLOCK_BYTES,
               "Sequence storage must preserve bounded RAW capture capacity");
_Static_assert(AUDIO_SEQUENCE_BYTES == 160000,
               "Five-second stereo 8 kHz S16 diagnostic prefix must remain bounded");

/* The single product/diagnostic arena also holds the 44-byte upload header.
 * Diagnostics use its first 160000 bytes, never a concurrent product session. */
#define AUDIO_PRODUCT_ARENA_BYTES (192000U + 44U)
_Static_assert(AUDIO_PRODUCT_ARENA_BYTES == 192044U, "Six-second product arena");

/* H1 diagnostics only: no accepted PCM alignment or physical microphone map.
 * Capture constants describe an explicitly lossy diagnostic representation. */
typedef struct {
    uint32_t acquired_count;
    uint32_t rx_queue_overflow_events;
    uint32_t capture_ms;
} audio_long_capture_report_t;

/* H1 records software driver observations, not acoustic or voltage evidence. */
typedef struct {
    uint32_t attempted_writes;
    uint32_t completed_writes;
    uint32_t bytes_written;
    uint32_t amp_enable_count;
    uint32_t amp_disable_count;
    uint32_t amp_still_enabled;
    uint32_t rx_was_enabled_at_end;
    uint32_t tx_queue_overflow_events;
    uint32_t write_failures;
    uint32_t preload_result;
    uint32_t last_write_error;
    uint32_t dma_sent_count;
    uint32_t lead_in_tx_complete;
    uint32_t dma_drain_complete;
    uint32_t drain_wait_error;
    uint32_t amplifier_error;
    esp_err_t operation_result;
} audio_tone_report_t;

typedef struct {
    audio_tone_report_t tone;
    uint32_t capture_samples;
    uint32_t capture_ms;
    uint32_t capture_rx_overflow_events;
    uint32_t replay_blocks;
    uint32_t replay_rx_overflow_events;
    uint32_t active_tx_queue_overflow_events;
    uint32_t amplifier_enable_calls;
    uint32_t amplifier_disable_calls;
    uint32_t inactive_after_replay;
    esp_err_t operation_result;
} audio_sequence_report_t;

_Static_assert(sizeof(uint32_t) == 4 &&
               offsetof(audio_tone_report_t, operation_result) == 64 &&
               sizeof(audio_tone_report_t) == 68,
               "H1 tone must have a 64-byte wire prefix and one internal result word");

esp_err_t audio_init(void);
#define AUDIO_PRODUCT_PCM_BYTES 320U
#define AUDIO_PRODUCT_BLOCK_SAMPLES 160U
/* Full-duplex AirPlay playback + capture: the shared audio lock is owned
 * by the playback task; capture runs as its own task reading RX blocks. */
esp_err_t audio_airplay_session_start(void);
esp_err_t audio_airplay_session_stop(void);
esp_err_t audio_airplay_write_pcm(const uint8_t *data, size_t length);
esp_err_t audio_airplay_read_block(int16_t mic0[AUDIO_PRODUCT_BLOCK_SAMPLES],
                                int16_t mic1[AUDIO_PRODUCT_BLOCK_SAMPLES],
                                int16_t ref[AUDIO_PRODUCT_BLOCK_SAMPLES]);
bool audio_airplay_session_active(void);
void audio_airplay_abort_session(void);
void audio_airplay_ref_stretch(uint32_t ppm);

/* One product session retains the audio lock. Capture uses 16k PCM16 mono;
 * an optional callback receives selected PCM blocks, independently of the
 * optional raw-I2S observer. Amp is never enabled during capture. */
/* Returning false ends capture cleanly; use this for wake-word detection. */
typedef bool (*audio_product_block_fn)(const int16_t *samples160, void *ctx);
/* Two microphones (slot 0 and slot 1) decimated to 16 kHz, 160 samples each. */
typedef bool (*audio_product_block2_fn)(const int16_t *mic0, const int16_t *mic1,
                                        size_t count, void *ctx);

/* AFE capture path: feeds MMNR (mic0, mic1, unused, playback reference) through
 * AEC + SE(BSS) + VADNet + WebRTC AGC, then NSNet2, and delivers enhanced
 * 10 ms mono blocks to callback (or copies them to destination). The optional
 * vad_speech_blocks counter reports VADNet speech blocks. */
typedef struct {
    unsigned vad_speech_blocks;
    unsigned emitted_blocks;
    unsigned fed_frames;
} audio_afe_capture_info_t;

esp_err_t audio_product_capture_afe_pcm(uint8_t *destination, size_t *length,
                                        size_t capacity, unsigned duration_ms,
                                        volatile const bool *stop,
                                        ykv_afe_block_fn callback,
                                        void *ctx,
                                        audio_afe_capture_info_t *info);

esp_err_t audio_product_capture_pcm(uint8_t *destination, size_t *length,
                                    size_t capacity, unsigned duration_ms,
                                    unsigned slot,
                                    volatile const bool *stop,
                                    audio_product_block_fn callback,
                                    void (*raw_block)(const uint8_t *, size_t, void *),
                                    void *ctx);

/* Both Voice HAT microphone slots (0 and 1) decimated to 16 kHz and delivered
 * as 10 ms blocks for two-channel WakeNet detection. */
esp_err_t audio_product_capture_pcm_2slot(uint8_t *destination, size_t *length,
                                          size_t capacity, unsigned duration_ms,
                                          volatile const bool *stop,
                                          audio_product_block2_fn callback,
                                          void *ctx);
esp_err_t audio_playback_start(void);
esp_err_t audio_playback_write(const uint8_t *data, size_t length);
esp_err_t audio_playback_finish(void);
/* Short Voice HAT acknowledgement tone played after a wake-word detection
 * before the STT capture starts. Uses the normal playback path so the
 * amplifier is enabled only while the tone is actually being emitted. */
esp_err_t audio_play_wake_tone(void);

bool audio_is_ready(void);
bool audio_is_tx_enabled(void);
esp_err_t audio_capture_raw(size_t *completed_blocks);
esp_err_t audio_capture_stream(audio_long_capture_report_t *report);
esp_err_t audio_sequence(uint32_t slot, audio_sequence_report_t *report);
const uint8_t *audio_long_buffer(void);
uint8_t *audio_product_capture_arena(void);
size_t audio_product_capture_arena_size(void);
const uint8_t *audio_raw_capture_buffer(void);
const uint32_t *audio_raw_capture_timestamps(void);
size_t audio_raw_capture_block_count(void);
esp_err_t audio_play_tone(uint32_t duration_ms, bool enable_amplifier,
                          audio_tone_report_t *report);

#endif

#ifndef YANKIVO_AUDIO_AFE_H
#define YANKIVO_AUDIO_AFE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#if defined(ESP_PLATFORM)
#include "model_path.h"
#endif

/* Two-microphone Voice HAT front end:
 *   AFE MMNR (mic0, mic1, unused, playback reference)
 *     AEC + SE(BSS/MISO) + VADNet + WebRTC AGC
 *   external NSNet2 on the enhanced mono output.
 * WakeNet10 remains an external model in wake.c so the same validated
 * wn10_alexa instance can consume the denoised output. Barge-in remains
 * disabled by product policy; the reference channel path is always present. */

#define YKV_AFE_INPUT_FORMAT "MMNR"
#define YKV_AFE_INPUT_CHANNELS 4U
#define YKV_AFE_SAMPLE_RATE 16000

typedef struct ykv_afe_session ykv_afe_session_t;

typedef struct {
    bool speech;          /* VADNet result for this enhanced block */
    float volume_dbfs;    /* AFE data_volume before AGC */
    int trigger_channel;  /* selected input channel, diagnostic only */
} ykv_afe_frame_info_t;

typedef bool (*ykv_afe_block_fn)(const int16_t *samples, size_t samples_count,
                                 const ykv_afe_frame_info_t *info, void *ctx);

#if defined(ESP_PLATFORM)
/* Load the already-validated embedded srmodels list once at startup. */
void ykv_afe_set_models(srmodel_list_t *models);
#endif

/* Create an AFE + NSNet2 processing session. Does not touch I2S. */
esp_err_t ykv_afe_session_open(ykv_afe_session_t **out, const char **error);
void ykv_afe_session_close(ykv_afe_session_t *session);

/* Feed interleaved-free channel blocks of 16 kHz mic0, mic1 and reference.
 * The callback receives enhanced, noise-suppressed mono PCM in 10 ms blocks.
 * Returning false from the callback stops the session (wake/end-of-speech). */
esp_err_t ykv_afe_session_feed(ykv_afe_session_t *session,
                               const int16_t *mic0, const int16_t *mic1,
                               const int16_t *ref, size_t frames,
                               ykv_afe_block_fn callback, void *ctx,
                               bool *callback_stopped);

/* Drain any completed AFE fetch result without feeding new input. */
void ykv_afe_session_drain(ykv_afe_session_t *session,
                           ykv_afe_block_fn callback, void *ctx,
                           bool *callback_stopped);
/* Pad and flush the final AFE/NSNet2 frames at capture end. */
void ykv_afe_session_finish(ykv_afe_session_t *session,
                            ykv_afe_block_fn callback, void *ctx);
/* Flush the internally buffered NSNet2 32 ms frame at capture end. */
void ykv_afe_session_flush(ykv_afe_session_t *session,
                           ykv_afe_block_fn callback, void *ctx);

/* Diagnostic counters (valid until session close). */
typedef struct {
    unsigned fed_frames;
    unsigned fetched_samples;
    unsigned emitted_blocks;
    unsigned vad_speech_blocks;
    int feed_chunk;
    int fetch_chunk;
} ykv_afe_stats_t;
void ykv_afe_session_stats(const ykv_afe_session_t *session,
                           ykv_afe_stats_t *stats);

#endif

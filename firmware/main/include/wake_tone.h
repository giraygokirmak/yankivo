#ifndef YANKIVO_WAKE_TONE_H
#define YANKIVO_WAKE_TONE_H

#include <stddef.h>
#include <stdint.h>

/* Short Voice HAT acknowledgement chime played after an accepted wake-word
 * recording start and before the STT capture opens the microphone. The PCM is
 * 48 kHz mono S16 stored in flash as 12 blocks of 480 frames (120 ms total).
 * Each block is rendered into 48 kHz stereo 32-bit I2S slots with the S16
 * sample in the two most-significant bytes of both lanes. */
#define YKV_WAKE_TONE_RATE 48000U
#define YKV_WAKE_TONE_BLOCK_FRAMES 480U
#define YKV_WAKE_TONE_BLOCKS 12U
#define YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES \
    (YKV_WAKE_TONE_BLOCK_FRAMES * 2U * 4U)

extern const int16_t ykv_wake_tone_pcm[];
extern const size_t ykv_wake_tone_pcm_frames;

/* Renders one 10 ms block starting at source frame `start_frame` into the
 * 48 kHz stereo 32-bit slot layout used by audio playback. Returns
 * YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES, or 0 for invalid arguments, capacity or
 * an out-of-range block. No heap allocation and no floating-point work. */
size_t ykv_wake_tone_render_block(const int16_t *pcm, size_t pcm_frames,
                                  size_t start_frame, uint8_t *out,
                                  size_t out_capacity);

#endif

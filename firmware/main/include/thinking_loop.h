#ifndef YANKIVO_THINKING_LOOP_H
#define YANKIVO_THINKING_LOOP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Thinking prompt sound kept as 8 kHz mono S16 PCM in flash (6,909 frames,
 * 13,818 bytes, 0.86 s; converted from the operator's heartbeat.wav). It is
 * played like a heartbeat: the whole prompt with a short taper at both edges,
 * then a silent gap, then again. The beat renders 48 kHz stereo 32-bit I2S
 * slots in 10 ms blocks (80 source frames, 6 repeats each, 3,840 bytes). */
#define YKV_THINKING_RATE 8000U
#define YKV_THINKING_BLOCK_SOURCE_FRAMES 80U
#define YKV_THINKING_BLOCK_OUTPUT_BYTES \
    (YKV_THINKING_BLOCK_SOURCE_FRAMES * (48000U / YKV_THINKING_RATE) * 2U * 4U)
#define YKV_THINKING_LEVELS 32U
#define YKV_THINKING_FADE_IN_FRAMES 4000U  /* 0.5 s at 8 kHz */
#define YKV_THINKING_FADE_OUT_FRAMES 2000U /* 0.25 s at 8 kHz */
#define YKV_THINKING_EDGE_FRAMES 160U      /* 20 ms taper on each beat edge */
#define YKV_THINKING_GAP_FRAMES 4800U      /* 0.60 s silence between beats */
/* The prompt plays at 40% of the TTS playback level (a Q16 master gain
 * applied on top of the fade/edge gains in ykv_thinking_render_beat). */
#define YKV_THINKING_VOLUME_Q16 ((40U << 16) / 100U)

/* Prompt PCM in flash (thinking_loop_data.c): 8 kHz mono S16, natural decay
 * preserved (no seam crossfade). */
extern const int16_t ykv_thinking_pcm[];
extern const size_t ykv_thinking_pcm_frames;

/* Beat period in 8 kHz source frames (prompt + gap). */
size_t ykv_thinking_cycle_frames(size_t pcm_frames);

/* Linear amplitude ramp in Q16 (0..65536): silent at frame 0, unity once
 * elapsed_frames reaches fade_in_frames. */
uint32_t ykv_thinking_gain_q16(uint32_t elapsed_frames, uint32_t fade_in_frames);

/* Per-beat edge taper in Q16: rises over the first edge_frames, unity in the
 * middle, falls back to zero at the last prompt frame so each beat starts and
 * ends without a click. Returns 0 for frames past the prompt. */
uint32_t ykv_thinking_edge_gain_q16(size_t frame, size_t pcm_frames,
                                    size_t edge_frames);

/* Per-segment peak levels for the panel/status indicator. */
void ykv_thinking_build_levels(const int16_t *pcm, size_t frames,
                               uint16_t *levels, size_t count);
unsigned ykv_thinking_level_percent(const uint16_t *levels, size_t count,
                                    size_t frame, size_t frames);

/* Renders `source_frames` (<= 80) 8 kHz mono samples starting at pcm[start]
 * into 48 kHz stereo 32-bit slots, repeating each source frame 6 times and
 * placing the 16-bit sample in the two most-significant bytes of each lane.
 * Returns the bytes written (source_frames * 48) or 0 when the capacity is
 * too small. */
size_t ykv_thinking_render_block(const int16_t *pcm, size_t pcm_frames,
                                 const int16_t *source, size_t source_frames,
                                 uint32_t gain_q16, uint8_t *out,
                                 size_t out_capacity);

/* Renders one full 10 ms beat block (80 source frames) starting at cycle
 * position `cycle_pos` of a heartbeat cycle of `pcm_frames + gap` frames.
 * Prompt positions carry the prompt sample scaled by gain_q16, the edge
 * taper and YKV_THINKING_VOLUME_Q16; positions in the gap are silent. The
 * block wraps at the cycle end. Returns 80 * 48 = 3,840 bytes or 0 on
 * invalid arguments/capacity. */
size_t ykv_thinking_render_beat(const int16_t *pcm, size_t pcm_frames,
                                size_t cycle_pos, size_t edge_frames,
                                uint32_t gain_q16, uint8_t *out,
                                size_t out_capacity);

#endif

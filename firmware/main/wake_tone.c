#include "wake_tone.h"

size_t ykv_wake_tone_render_block(const int16_t *pcm, size_t pcm_frames,
                                  size_t start_frame, uint8_t *out,
                                  size_t out_capacity)
{
    if (pcm == NULL || out == NULL ||
        out_capacity < YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES ||
        start_frame > pcm_frames ||
        pcm_frames - start_frame < YKV_WAKE_TONE_BLOCK_FRAMES) {
        return 0U;
    }
    size_t offset = 0U;
    for (size_t i = 0U; i < YKV_WAKE_TONE_BLOCK_FRAMES; ++i) {
        const uint16_t bits = (uint16_t)pcm[start_frame + i];
        for (unsigned channel = 0U; channel < 2U; ++channel) {
            out[offset++] = 0U;
            out[offset++] = 0U;
            out[offset++] = (uint8_t)bits;
            out[offset++] = (uint8_t)(bits >> 8);
        }
    }
    return offset;
}

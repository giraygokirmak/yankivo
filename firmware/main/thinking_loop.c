#include "thinking_loop.h"

size_t ykv_thinking_cycle_frames(size_t pcm_frames)
{
    return pcm_frames + YKV_THINKING_GAP_FRAMES;
}

uint32_t ykv_thinking_gain_q16(uint32_t elapsed_frames, uint32_t fade_in_frames)
{
    if (fade_in_frames == 0U || elapsed_frames >= fade_in_frames) {
        return 1U << 16;
    }
    return (uint32_t)(((uint64_t)elapsed_frames << 16) / fade_in_frames);
}

uint32_t ykv_thinking_edge_gain_q16(size_t frame, size_t pcm_frames,
                                    size_t edge_frames)
{
    if (frame >= pcm_frames) return 0U;
    if (edge_frames == 0U || pcm_frames < 2U * edge_frames) {
        return frame == 0U && edge_frames != 0U ? 0U : 1U << 16;
    }
    if (frame < edge_frames) {
        return (uint32_t)(((uint64_t)frame << 16) / edge_frames);
    }
    const size_t from_end = pcm_frames - 1U - frame;
    if (from_end < edge_frames) {
        return (uint32_t)(((uint64_t)from_end << 16) / edge_frames);
    }
    return 1U << 16;
}

void ykv_thinking_build_levels(const int16_t *pcm, size_t frames,
                               uint16_t *levels, size_t count)
{
    if (levels == NULL || count == 0U) return;
    for (size_t i = 0U; i < count; ++i) levels[i] = 0U;
    if (pcm == NULL || frames == 0U) return;
    for (size_t i = 0U; i < frames; ++i) {
        const size_t bucket = i * count / frames;
        int32_t value = pcm[i];
        if (value < 0) value = -value;
        if (value > 32767) value = 32767;
        if ((uint16_t)value > levels[bucket]) levels[bucket] = (uint16_t)value;
    }
}

unsigned ykv_thinking_level_percent(const uint16_t *levels, size_t count,
                                    size_t frame, size_t frames)
{
    if (levels == NULL || count == 0U || frames == 0U) return 0U;
    const size_t bucket = (frame % frames) * count / frames;
    const uint32_t value = levels[bucket];
    if (value >= 32768U) return 100U;
    return (unsigned)(value * 100U / 32768U);
}

static size_t render_scaled(const int16_t *samples, const uint32_t *gains,
                            size_t count, uint8_t *out)
{
    const unsigned repeat = 48000U / YKV_THINKING_RATE;
    size_t offset = 0U;
    for (size_t i = 0U; i < count; ++i) {
        const uint32_t gain = gains[i];
        const int32_t scaled =
            ((int32_t)samples[i] * (int32_t)gain + ((gain < (1U << 16)) ? 32768 : 0)) >> 16;
        int16_t value = (int16_t)scaled;
        if (scaled > 32767) value = 32767;
        if (scaled < -32768) value = -32768;
        const uint16_t bits = (uint16_t)value;
        for (unsigned r = 0U; r < repeat; ++r) {
            for (unsigned channel = 0U; channel < 2U; ++channel) {
                out[offset++] = 0U;
                out[offset++] = 0U;
                out[offset++] = (uint8_t)bits;
                out[offset++] = (uint8_t)(bits >> 8);
            }
        }
    }
    return offset;
}

size_t ykv_thinking_render_block(const int16_t *pcm, size_t pcm_frames,
                                 const int16_t *source, size_t source_frames,
                                 uint32_t gain_q16, uint8_t *out,
                                 size_t out_capacity)
{
    (void)pcm;
    (void)pcm_frames;
    if (source == NULL || out == NULL || source_frames == 0U ||
        source_frames > YKV_THINKING_BLOCK_SOURCE_FRAMES || gain_q16 > (1U << 16)) {
        return 0U;
    }
    const unsigned repeat = 48000U / YKV_THINKING_RATE;
    const size_t need = source_frames * repeat * 2U * 4U;
    if (out_capacity < need) return 0U;
    uint32_t gains[YKV_THINKING_BLOCK_SOURCE_FRAMES];
    for (size_t i = 0U; i < source_frames; ++i) gains[i] = gain_q16;
    return render_scaled(source, gains, source_frames, out);
}

size_t ykv_thinking_render_beat(const int16_t *pcm, size_t pcm_frames,
                                size_t cycle_pos, size_t edge_frames,
                                uint32_t gain_q16, uint8_t *out,
                                size_t out_capacity)
{
    if (pcm == NULL || out == NULL || pcm_frames == 0U ||
        gain_q16 > (1U << 16) ||
        out_capacity < YKV_THINKING_BLOCK_OUTPUT_BYTES) {
        return 0U;
    }
    const size_t cycle = ykv_thinking_cycle_frames(pcm_frames);
    if (cycle_pos >= cycle) return 0U;
    int16_t samples[YKV_THINKING_BLOCK_SOURCE_FRAMES];
    uint32_t gains[YKV_THINKING_BLOCK_SOURCE_FRAMES];
    for (size_t i = 0U; i < YKV_THINKING_BLOCK_SOURCE_FRAMES; ++i) {
        const size_t frame = (cycle_pos + i) % cycle;
        if (frame >= pcm_frames) {
            samples[i] = 0;
            gains[i] = 0U;
            continue;
        }
        const uint32_t edge = ykv_thinking_edge_gain_q16(frame, pcm_frames,
                                                         edge_frames);
        uint32_t combined =
            (uint32_t)(((uint64_t)gain_q16 * edge) >> 16);
        if (combined > (1U << 16)) combined = 1U << 16;
        combined = (uint32_t)(((uint64_t)combined * YKV_THINKING_VOLUME_Q16) >> 16);
        samples[i] = pcm[frame];
        gains[i] = combined > (1U << 16) ? (1U << 16) : combined;
    }
    return render_scaled(samples, gains, YKV_THINKING_BLOCK_SOURCE_FRAMES, out);
}

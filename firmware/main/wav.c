#include "wav.h"

#include <string.h>

static uint16_t read16(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void write32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4U; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

void ykv_wav_write_header(uint8_t out[YKV_WAV_HEADER_BYTES], uint32_t pcm_bytes)
{
    memset(out, 0, YKV_WAV_HEADER_BYTES);
    memcpy(out, "RIFF", 4U);
    write32(out + 4U, pcm_bytes + 36U);
    memcpy(out + 8U, "WAVEfmt ", 8U);
    write32(out + 16U, 16U);
    write16(out + 20U, 1U);
    write16(out + 22U, 1U);
    write32(out + 24U, 16000U);
    write32(out + 28U, 32000U);
    write16(out + 32U, 2U);
    write16(out + 34U, 16U);
    memcpy(out + 36U, "data", 4U);
    write32(out + 40U, pcm_bytes);
}

bool ykv_wav_parse(const uint8_t *input, size_t length, ykv_wav_info_t *info)
{
    if (input == NULL || info == NULL || length < 12U ||
        memcmp(input, "RIFF", 4U) != 0 || memcmp(input + 8U, "WAVE", 4U) != 0) {
        return false;
    }
    const uint32_t declared = read32(input + 4U);
    if (declared > length - 8U || declared < 4U) {
        return false;
    }
    const size_t riff_end = declared + 8U;
    size_t offset = 12U;
    bool got_fmt = false;
    bool got_data = false;
    uint16_t channels = 0U;
    while (offset <= riff_end && riff_end - offset >= 8U) {
        const uint32_t chunk_length = read32(input + offset + 4U);
        const size_t available = riff_end - offset - 8U;
        if (chunk_length > available) {
            return false;
        }
        if (memcmp(input + offset, "fmt ", 4U) == 0) {
            if (got_fmt || chunk_length < 16U) {
                return false;
            }
            const uint16_t format = read16(input + offset + 8U);
            channels = read16(input + offset + 10U);
            info->channels = channels;
            info->fmt_offset = offset;
            info->source_rate = read32(input + offset + 12U);
            const uint16_t bits = read16(input + offset + 22U);
            const uint16_t align = read16(input + offset + 20U);
            if (format != 1U || (channels != 1U && channels != 2U) || bits != 16U ||
                (info->source_rate != 16000U && info->source_rate != 24000U &&
                 info->source_rate != 48000U) ||
                align != 2U * channels || read32(input + offset + 16U) !=
                                           info->source_rate * align) {
                return false;
            }
            got_fmt = true;
        } else if (memcmp(input + offset, "data", 4U) == 0) {
            if (!got_fmt || got_data) {
                return false;
            }
            info->data_offset = offset + 8U;
            info->data_bytes = chunk_length;
            got_data = true;
        }
        offset += 8U + (size_t)chunk_length + (chunk_length & 1U);
    }
    if (!got_fmt || !got_data || info->data_bytes == 0U ||
        info->data_bytes % (2U * channels) != 0U || info->data_offset > length ||
        length - info->data_offset < info->data_bytes) {
        return false;
    }
    return true;
}

static bool emit_frame(uint8_t *buffer, size_t *used, size_t capacity,
                       int16_t left, int16_t right, bool *played,
                       ykv_wav_block_sink_t sink, void *context)
{
    /* PCM S16 is left-aligned into the two most-significant I2S bytes. */
    if (*used + 8U > capacity) {
        if (*used == 0U || !*played || !sink(buffer, *used, context)) {
            return false;
        }
        *used = 0U;
        *played = false;
    }
    /* I2S is configured for 32-bit stereo slots. Preserve source L/R for
     * stereo PCM; for mono, the same sample is assigned to both channels. */
    const int16_t channels[2] = {left, right};
    for (size_t channel = 0; channel < 2U; ++channel) {
        const size_t offset = *used + 4U * channel;
        buffer[offset] = 0U;
        buffer[offset + 1U] = 0U;
        buffer[offset + 2U] = (uint8_t)channels[channel];
        buffer[offset + 3U] = (uint8_t)((uint16_t)channels[channel] >> 8);
    }
    *used += 8U;
    *played = true;
    return true;
}

bool ykv_wav_play_blocks(const uint8_t *input, size_t input_length,
                         ykv_wav_block_sink_t sink, void *context,
                         uint8_t *decode_buffer, size_t decode_capacity,
                         size_t *samples_written)
{
    ykv_wav_info_t info;
    if (sink == NULL || decode_buffer == NULL || samples_written == NULL ||
        !ykv_wav_parse(input, input_length, &info)) {
        return false;
    }
    *samples_written = 0U;
    size_t used = 0U;
    bool played = false;
    const unsigned repeat = 48000U / info.source_rate;
    const unsigned channels = info.channels;
    for (size_t offset = 0; offset < info.data_bytes; offset += 2U * channels) {
        const int16_t left = (int16_t)read16(input + info.data_offset + offset);
        const int16_t right = channels == 2U
            ? (int16_t)read16(input + info.data_offset + offset + 2U) : left;
        for (unsigned r = 0; r < repeat; ++r) {
            if (!emit_frame(decode_buffer, &used, decode_capacity, left, right,
                            &played, sink, context)) {
                return false;
            }
            ++*samples_written;
        }
    }
    /* Finish with complete frames only. Tiny caller buffers are rejected by
     * emit_frame rather than spinning or leaving a short DMA write. */
    if (used != 0U) {
        if (used % 8U != 0U || !sink(decode_buffer, used, context)) return false;
    }
    return true;
}

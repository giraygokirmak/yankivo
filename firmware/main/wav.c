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

static void write_header(uint8_t out[YKV_WAV_HEADER_BYTES], uint32_t riff_bytes,
                         uint32_t pcm_bytes)
{
    memset(out, 0, YKV_WAV_HEADER_BYTES);
    memcpy(out, "RIFF", 4U);
    write32(out + 4U, riff_bytes);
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

void ykv_wav_write_header(uint8_t out[YKV_WAV_HEADER_BYTES], uint32_t pcm_bytes)
{
    write_header(out, pcm_bytes + 36U, pcm_bytes);
}

void ykv_wav_write_streaming_header(uint8_t out[YKV_WAV_HEADER_BYTES])
{
    write_header(out, UINT32_MAX, UINT32_MAX);
}

#define WAV_OUTPUT_RATE 48000U
#define WAV_RATE_MIN 8000U
#define WAV_RATE_MAX 96000U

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
                info->source_rate < WAV_RATE_MIN ||
                info->source_rate > WAV_RATE_MAX ||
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
    const unsigned channels = info.channels;
    const size_t frames = info.data_bytes / (2U * channels);
    const unsigned repeat = WAV_OUTPUT_RATE / info.source_rate;
    const bool resample = WAV_OUTPUT_RATE % info.source_rate != 0U;
    *samples_written = 0U;
    size_t used = 0U;
    bool played = false;
    if (!resample) {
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
    } else {
        const uint64_t step = ((uint64_t)info.source_rate << 32) / WAV_OUTPUT_RATE;
        const uint64_t one = 1ULL << 32;
        int16_t prev_left = 0, prev_right = 0;
        uint64_t phase = 0U;
        bool have_prev = false;
        for (size_t index = 0; index < frames; ++index) {
            const uint8_t *source = input + info.data_offset + index * 2U * channels;
            const int16_t left = (int16_t)read16(source);
            const int16_t right = channels == 2U
                ? (int16_t)read16(source + 2U) : left;
            if (!have_prev) {
                if (!emit_frame(decode_buffer, &used, decode_capacity, left, right,
                                &played, sink, context)) {
                    return false;
                }
                ++*samples_written;
                prev_left = left;
                prev_right = right;
                phase = step;
                have_prev = true;
                continue;
            }
            while (phase < one) {
                const int64_t out_left = (int64_t)prev_left +
                    (((int64_t)left - prev_left) * (int64_t)phase) / (int64_t)one;
                const int64_t out_right = (int64_t)prev_right +
                    (((int64_t)right - prev_right) * (int64_t)phase) / (int64_t)one;
                if (!emit_frame(decode_buffer, &used, decode_capacity,
                                (int16_t)out_left, (int16_t)out_right, &played,
                                sink, context)) {
                    return false;
                }
                ++*samples_written;
                phase += step;
            }
            phase -= one;
            prev_left = left;
            prev_right = right;
        }
    }
    /* Finish with complete frames only. Tiny caller buffers are rejected by
     * emit_frame rather than spinning or leaving a short DMA write. */
    if (used != 0U) {
        if (used % 8U != 0U || !sink(decode_buffer, used, context)) return false;
    }
    return true;
}

enum {
    WAV_STREAM_RIFF = 0,
    WAV_STREAM_CHUNK_HEADER,
    WAV_STREAM_FMT,
    WAV_STREAM_SKIP,
    WAV_STREAM_DATA,
    WAV_STREAM_DONE
};

bool ykv_wav_stream_init_gain(ykv_wav_stream_t *stream, uint32_t total_length,
                              uint8_t *decode_buffer, size_t decode_capacity,
                              uint16_t gain_percent)
{
    if (stream == NULL || decode_buffer == NULL || decode_capacity < 8U ||
        total_length < YKV_WAV_HEADER_BYTES ||
        gain_percent < YKV_TTS_PLAYBACK_GAIN_MIN_PERCENT ||
        gain_percent > YKV_TTS_PLAYBACK_GAIN_MAX_PERCENT) {
        return false;
    }
    memset(stream, 0, sizeof(*stream));
    stream->state = WAV_STREAM_RIFF;
    stream->total_length = total_length;
    stream->decode_buffer = decode_buffer;
    stream->decode_capacity = decode_capacity;
    stream->gain_q16 = ((uint32_t)gain_percent << 16) / 100U;
    return true;
}

bool ykv_wav_stream_init(ykv_wav_stream_t *stream, uint32_t total_length,
                         uint8_t *decode_buffer, size_t decode_capacity)
{
    return ykv_wav_stream_init_gain(stream, total_length, decode_buffer,
                                    decode_capacity,
                                    YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT);
}

bool ykv_wav_stream_init_unknown_gain(ykv_wav_stream_t *stream,
                                      uint8_t *decode_buffer,
                                      size_t decode_capacity,
                                      uint16_t gain_percent)
{
    /* UINT32_MAX marks an unknown total length: feed() does not bound the
     * stream and finish() treats EOF as the end of the WAV. */
    return ykv_wav_stream_init_gain(stream, UINT32_MAX, decode_buffer,
                                    decode_capacity, gain_percent);
}

bool ykv_wav_stream_init_unknown(ykv_wav_stream_t *stream,
                                 uint8_t *decode_buffer, size_t decode_capacity)
{
    return ykv_wav_stream_init_unknown_gain(
        stream, decode_buffer, decode_capacity,
        YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT);
}

static int16_t stream_apply_gain(int16_t sample, uint32_t gain_q16)
{
    const int64_t scaled = ((int64_t)sample * (int64_t)gain_q16) >> 16;
    if (scaled > 32767) return 32767;
    if (scaled < -32768) return -32768;
    return (int16_t)scaled;
}

static bool stream_emit_frame(ykv_wav_stream_t *stream, int16_t left, int16_t right,
                              ykv_wav_block_sink_t sink, void *context)
{
    if (stream->decode_used + 8U > stream->decode_capacity) {
        if (stream->decode_used == 0U || !stream->played ||
            !sink(stream->decode_buffer, stream->decode_used, context)) {
            return false;
        }
        stream->decode_used = 0U;
        stream->played = false;
    }
    const int16_t channels[2] = {
        stream_apply_gain(left, stream->gain_q16),
        stream_apply_gain(right, stream->gain_q16),
    };
    for (size_t channel = 0; channel < 2U; ++channel) {
        const size_t offset = stream->decode_used + 4U * channel;
        stream->decode_buffer[offset] = 0U;
        stream->decode_buffer[offset + 1U] = 0U;
        stream->decode_buffer[offset + 2U] = (uint8_t)channels[channel];
        stream->decode_buffer[offset + 3U] = (uint8_t)((uint16_t)channels[channel] >> 8);
    }
    stream->decode_used += 8U;
    stream->played = true;
    ++stream->samples_written;
    return true;
}

bool ykv_wav_stream_feed(ykv_wav_stream_t *stream, const uint8_t *data, size_t length,
                         ykv_wav_block_sink_t sink, void *context)
{
    if (stream == NULL || sink == NULL || (data == NULL && length != 0U) ||
        stream->failed || stream->decode_buffer == NULL) {
        return false;
    }
    if (stream->total_length != UINT32_MAX &&
        length > (size_t)(stream->total_length - stream->consumed)) {
        stream->failed = true;
        return false;
    }
    size_t offset = 0U;
    while (offset < length && !stream->failed) {
        switch (stream->state) {
        case WAV_STREAM_RIFF:
            while (offset < length && stream->header_used < sizeof(stream->header)) {
                stream->header[stream->header_used++] = data[offset++];
            }
            if (stream->header_used == sizeof(stream->header)) {
                const uint32_t declared = read32(stream->header + 4U);
                /* 0xFFFFFFFF is the conventional "length known only at EOF"
                 * marker written by streaming TTS responses. */
                const bool unknown_riff = declared == UINT32_MAX;
                if (memcmp(stream->header, "RIFF", 4U) != 0 ||
                    memcmp(stream->header + 8U, "WAVE", 4U) != 0 ||
                    declared < 4U ||
                    (!unknown_riff && declared > stream->total_length - 8U)) {
                    stream->failed = true;
                } else {
                    stream->state = WAV_STREAM_CHUNK_HEADER;
                }
            }
            break;
        case WAV_STREAM_CHUNK_HEADER:
            while (offset < length && stream->chunk_header_used < sizeof(stream->chunk_header)) {
                stream->chunk_header[stream->chunk_header_used++] = data[offset++];
            }
            if (stream->chunk_header_used == sizeof(stream->chunk_header)) {
                const uint32_t size = read32(stream->chunk_header + 4U);
                stream->chunk_header_used = 0U;
                if (memcmp(stream->chunk_header, "fmt ", 4U) == 0) {
                    if (stream->got_fmt || size < 16U || size > stream->total_length) {
                        stream->failed = true;
                    } else {
                        stream->chunk_size = size;
                        stream->chunk_left = size;
                        stream->fmt_used = 0U;
                        stream->state = WAV_STREAM_FMT;
                    }
                } else if (memcmp(stream->chunk_header, "data", 4U) == 0) {
                    const bool unknown_data = size == UINT32_MAX;
                    if (!stream->got_fmt || stream->data_started || size == 0U ||
                        (!unknown_data && size > stream->total_length) ||
                        (!unknown_data &&
                         size % (2U * (uint32_t)stream->channels) != 0U)) {
                        stream->failed = true;
                    } else {
                        stream->data_bytes = unknown_data ? 0U : size;
                        stream->data_left = unknown_data ? 0U : size;
                        stream->data_unknown = unknown_data;
                        stream->data_started = true;
                        stream->state = WAV_STREAM_DATA;
                    }
                } else {
                    if (size > UINT32_MAX - (size & 1U)) {
                        stream->failed = true;
                    } else {
                        stream->chunk_left = size + (size & 1U);
                        stream->state = stream->chunk_left == 0U
                            ? WAV_STREAM_CHUNK_HEADER : WAV_STREAM_SKIP;
                    }
                }
            }
            break;
        case WAV_STREAM_FMT:
            while (offset < length && stream->chunk_left != 0U) {
                const uint8_t byte = data[offset++];
                if (stream->fmt_used < sizeof(stream->fmt)) {
                    stream->fmt[stream->fmt_used++] = byte;
                }
                --stream->chunk_left;
            }
            if (stream->chunk_left == 0U) {
                const uint16_t format = read16(stream->fmt + 0U);
                const uint16_t channels = read16(stream->fmt + 2U);
                const uint32_t rate = read32(stream->fmt + 4U);
                const uint32_t byte_rate = read32(stream->fmt + 8U);
                const uint16_t align = read16(stream->fmt + 12U);
                const uint16_t bits = read16(stream->fmt + 14U);
                if (stream->fmt_used != sizeof(stream->fmt) || format != 1U ||
                    (channels != 1U && channels != 2U) || bits != 16U ||
                    rate < WAV_RATE_MIN || rate > WAV_RATE_MAX ||
                    align != 2U * channels || byte_rate != rate * align) {
                    stream->failed = true;
                } else {
                    stream->channels = channels;
                    stream->source_rate = rate;
                    stream->resample = WAV_OUTPUT_RATE % rate != 0U;
                    stream->resample_step = stream->resample
                        ? ((uint64_t)rate << 32) / WAV_OUTPUT_RATE : 0U;
                    stream->got_fmt = true;
                    stream->chunk_left = stream->chunk_size & 1U;
                    stream->state = stream->chunk_left == 0U
                        ? WAV_STREAM_CHUNK_HEADER : WAV_STREAM_SKIP;
                }
            }
            break;
        case WAV_STREAM_SKIP: {
            const size_t available = length - offset;
            const size_t take = available < (size_t)stream->chunk_left
                ? available : (size_t)stream->chunk_left;
            offset += take;
            stream->chunk_left -= (uint32_t)take;
            if (stream->chunk_left == 0U) stream->state = WAV_STREAM_CHUNK_HEADER;
            break;
        }
        case WAV_STREAM_DATA: {
            const size_t frame_bytes = 2U * (size_t)stream->channels;
            const unsigned repeat = WAV_OUTPUT_RATE / stream->source_rate;
            const bool unknown = stream->data_unknown;
            while (offset < length && (unknown || stream->data_left != 0U)) {
                const size_t need = frame_bytes - stream->sample_used;
                size_t available = length - offset;
                if (available > need) available = need;
                if (!unknown && available > (size_t)stream->data_left) {
                    available = stream->data_left;
                }
                if (unknown) {
                    stream->data_bytes += (uint32_t)available;
                } else {
                    stream->data_left -= (uint32_t)available;
                }
                memcpy(stream->sample + stream->sample_used, data + offset, available);
                stream->sample_used += (uint8_t)available;
                offset += available;
                if (stream->sample_used == frame_bytes) {
                    const int16_t left = (int16_t)read16(stream->sample);
                    const int16_t right = stream->channels == 2U
                        ? (int16_t)read16(stream->sample + 2U) : left;
                    stream->sample_used = 0U;
                    if (!stream->resample) {
                        for (unsigned r = 0; r < repeat; ++r) {
                            if (!stream_emit_frame(stream, left, right, sink, context)) {
                                stream->failed = true;
                                break;
                            }
                        }
                    } else if (!stream->resample_have_prev) {
                        if (!stream_emit_frame(stream, left, right, sink, context)) {
                            stream->failed = true;
                        } else {
                            stream->prev_left = left;
                            stream->prev_right = right;
                            stream->resample_phase = stream->resample_step;
                            stream->resample_have_prev = true;
                        }
                    } else {
                        const uint64_t one = 1ULL << 32;
                        const int16_t prev_left = stream->prev_left;
                        const int16_t prev_right = stream->prev_right;
                        while (stream->resample_phase < one) {
                            const int64_t out_left = (int64_t)prev_left +
                                (((int64_t)left - prev_left) *
                                 (int64_t)stream->resample_phase) / (int64_t)one;
                            const int64_t out_right = (int64_t)prev_right +
                                (((int64_t)right - prev_right) *
                                 (int64_t)stream->resample_phase) / (int64_t)one;
                            if (!stream_emit_frame(stream, (int16_t)out_left,
                                                   (int16_t)out_right, sink, context)) {
                                stream->failed = true;
                                break;
                            }
                            stream->resample_phase += stream->resample_step;
                        }
                        if (stream->failed) break;
                        stream->resample_phase -= one;
                        stream->prev_left = left;
                        stream->prev_right = right;
                    }
                    if (stream->failed) break;
                }
            }
            if (!stream->failed && !unknown && stream->data_left == 0U &&
                stream->sample_used == 0U) {
                stream->state = WAV_STREAM_DONE;
            }
            break;
        }
        case WAV_STREAM_DONE:
        default:
            offset = length;
            break;
        }
    }
    stream->consumed += (uint32_t)length;
    return !stream->failed;
}

bool ykv_wav_stream_finish(ykv_wav_stream_t *stream,
                           ykv_wav_block_sink_t sink, void *context,
                           size_t *samples_written)
{
    if (samples_written != NULL) *samples_written = 0U;
    if (stream == NULL || sink == NULL || stream->failed ||
        (stream->total_length != UINT32_MAX &&
         stream->consumed != stream->total_length) ||
        stream->samples_written == 0U) {
        return false;
    }
    if (stream->data_unknown) {
        /* An unknown-size data chunk ends at EOF; it must always end on a
         * whole sample frame with at least one byte of PCM. */
        if (stream->state != WAV_STREAM_DATA || stream->data_bytes == 0U ||
            stream->sample_used != 0U) {
            return false;
        }
        stream->state = WAV_STREAM_DONE;
    } else if (stream->state != WAV_STREAM_DONE || stream->data_bytes == 0U ||
               stream->data_left != 0U || stream->sample_used != 0U) {
        return false;
    }
    if (stream->decode_used != 0U) {
        if (stream->decode_used % 8U != 0U ||
            !sink(stream->decode_buffer, stream->decode_used, context)) {
            return false;
        }
        stream->decode_used = 0U;
    }
    if (samples_written != NULL) *samples_written = stream->samples_written;
    return true;
}

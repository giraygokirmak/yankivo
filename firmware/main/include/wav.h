#ifndef YANKIVO_WAV_H
#define YANKIVO_WAV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_config.h"

#define YKV_WAV_HEADER_BYTES 44U
#define YKV_TTS_RESPONSE_MAX 196608U
#define YKV_TTS_DECODE_BUFFER_BYTES 1024U
/* Plain ESP32 has no PSRAM. Product PCM reuses the H1 capture arena, keeping
 * a separate contiguous TTS response bounded at <= 192 KiB. */
#define YKV_PRODUCT_RECORD_MS 6000U
#define YKV_PRODUCT_PCM_BYTES (APP_CONFIG_STT_UPLOAD_MAX - YKV_WAV_HEADER_BYTES)

typedef bool (*ykv_wav_block_sink_t)(const uint8_t *ptr, size_t length, void *context);

typedef struct {
    uint32_t source_rate;
    uint16_t channels;
    size_t fmt_offset;
    size_t data_offset;
    size_t data_bytes;
} ykv_wav_info_t;

/* Incremental RIFF/WAVE decoder for streams too large to retain in RAM.
 * feed() accepts arbitrary byte boundaries and emits the same 48 kHz 32-bit
 * stereo I2S frames as ykv_wav_play_blocks(). finish() requires a complete
 * data chunk and at least one emitted frame. */
typedef struct {
    uint32_t total_length;
    uint32_t consumed;
    uint32_t chunk_size;
    uint32_t chunk_left;
    uint32_t source_rate;
    uint32_t data_bytes;
    uint32_t data_left;
    size_t samples_written;
    uint8_t *decode_buffer;
    size_t decode_capacity;
    size_t decode_used;
    uint8_t state;
    uint8_t header[12];
    uint8_t header_used;
    uint8_t chunk_header[8];
    uint8_t chunk_header_used;
    uint8_t fmt[16];
    uint8_t fmt_used;
    uint8_t sample[4];
    uint8_t sample_used;
    uint16_t channels;
    bool got_fmt;
    bool data_started;
    bool data_unknown;
    bool played;
    bool failed;
    /* General-rate path (rates that do not divide 48 kHz exactly, e.g. the
     * 22.05 kHz produced by piper voices): Q32 phase accumulator between the
     * previous and the next 48 kHz output position, linear interpolation. */
    bool resample;
    bool resample_have_prev;
    int16_t prev_left;
    int16_t prev_right;
    uint64_t resample_step;
    uint64_t resample_phase;
    /* Q16 amplitude gain applied to every emitted 48 kHz stereo frame. */
    uint32_t gain_q16;
} ykv_wav_stream_t;

/* Serialize a PCM16 mono 16k WAV over I2S without a contiguous multipart
 * allocation. The transport uses hosts/protobuf-neutral little endian. */
void ykv_wav_write_header(uint8_t out[YKV_WAV_HEADER_BYTES], uint32_t pcm_bytes);
/* Header for a body whose final PCM length is known only after streaming is
 * over. RIFF and data sizes use the conventional 0xFFFFFFFF "unknown length"
 * marker so decoders read the data chunk up to EOF. */
void ykv_wav_write_streaming_header(uint8_t out[YKV_WAV_HEADER_BYTES]);
bool ykv_wav_parse(const uint8_t *input, size_t length, ykv_wav_info_t *info);

/* Decoder consumes whole TTS WAV blocks and validates RIFF/fmt/data layout
 * before emitting any PCM to the playback sink. Supported source formats:
 * PCM16 mono or stereo, 8-96 kHz. Rates that divide 48 kHz exactly (16/24/48)
 * are repeated without interpolation; other rates (e.g. 22.05 kHz piper
 * output) are converted with bounded linear interpolation. Stereo input is
 * reduced to the 48 kHz stereo 32-bit I2S frame format the codec expects. */
bool ykv_wav_play_blocks(const uint8_t *input, size_t input_length,
                         ykv_wav_block_sink_t sink, void *context,
                         uint8_t *decode_buffer, size_t decode_capacity,
                         size_t *samples_written);

bool ykv_wav_stream_init(ykv_wav_stream_t *stream, uint32_t total_length,
                         uint8_t *decode_buffer, size_t decode_capacity);
/* Streaming variant whose final byte count is unknown: the body ends at EOF
 * and finish() completes an unknown-size data chunk (0xFFFFFFFF) there. */
bool ykv_wav_stream_init_unknown(ykv_wav_stream_t *stream,
                                 uint8_t *decode_buffer, size_t decode_capacity);
/* Same streaming initialization with a local playback gain in percent
 * (YKV_TTS_PLAYBACK_GAIN_MIN_PERCENT..YKV_TTS_PLAYBACK_GAIN_MAX_PERCENT,
 * 100 = unity). Gain is applied to each emitted 48 kHz stereo frame after
 * decode/resampling and saturates to the signed 16-bit range. */
bool ykv_wav_stream_init_gain(ykv_wav_stream_t *stream, uint32_t total_length,
                              uint8_t *decode_buffer, size_t decode_capacity,
                              uint16_t gain_percent);
bool ykv_wav_stream_init_unknown_gain(ykv_wav_stream_t *stream,
                                      uint8_t *decode_buffer,
                                      size_t decode_capacity,
                                      uint16_t gain_percent);
bool ykv_wav_stream_feed(ykv_wav_stream_t *stream, const uint8_t *data, size_t length,
                         ykv_wav_block_sink_t sink, void *context);
bool ykv_wav_stream_finish(ykv_wav_stream_t *stream,
                           ykv_wav_block_sink_t sink, void *context,
                           size_t *samples_written);

#endif

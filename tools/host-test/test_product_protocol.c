#include "json_protocol.h"
#include "thinking_loop.h"
#include "wake_tone.h"
#include "wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failures;

#define CHECK(condition) do { if (!(condition)) { \
    (void)fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, #condition); \
    ++s_failures; } } while (0)

static bool put32(unsigned char *p, unsigned value)
{
    if (p == NULL) return false;
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
    return true;
}

typedef struct {
    unsigned char *bytes;
    size_t used;
    size_t capacity;
} sink_t;

static bool sink(const uint8_t *data, size_t length, void *context)
{
    sink_t *out = (sink_t *)context;
    if (out->used + length > out->capacity) return false;
    memcpy(out->bytes + out->used, data, length);
    out->used += length;
    return true;
}

static bool contains(const unsigned char *data, size_t length, const char *needle)
{
    const size_t n = strlen(needle);
    for (size_t i = 0; n <= length && i <= length - n; ++i) {
        if (memcmp(data + i, needle, n) == 0) return true;
    }
    return false;
}

static unsigned sample_word(const unsigned char *p)
{
    return (unsigned)p[3] << 24 | (unsigned)p[2] << 16 |
           (unsigned)p[1] << 8 | p[0];
}

static void test_wav_round_trip(void)
{
    uint8_t *full = NULL;
    uint8_t decode[64];
    const unsigned cases[][2] = {{16000, 1}, {24000, 1}, {48000, 1},
                                 {16000, 2}, {24000, 2}, {48000, 2}};
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        const unsigned rate = cases[c][0], channels = cases[c][1];
        const size_t pcm_bytes = 3U * channels * 2U;
        const size_t length = YKV_WAV_HEADER_BYTES + pcm_bytes;
        full = (uint8_t *)malloc(length);
        CHECK(full != NULL);
        if (full == NULL) continue;
        ykv_wav_write_header(full, (uint32_t)pcm_bytes);
        /* This fixture is explicitly little-endian; no packed struct cast. */
        full[22] = (uint8_t)channels;
        full[23] = (uint8_t)(channels >> 8);
        full[24] = (uint8_t)rate;
        full[25] = (uint8_t)(rate >> 8);
        full[26] = (uint8_t)(rate >> 16);
        full[27] = (uint8_t)(rate >> 24);
        put32(full + 28, rate * channels * 2U);
        full[32] = (uint8_t)(channels * 2U);
        for (unsigned ch = 0; ch < channels; ++ch) {
            full[44 + 2 * ch] = 0x34;
            full[44 + 2 * ch + 1] = 0x12;
        }
        ykv_wav_info_t info;
        CHECK(ykv_wav_parse(full, length, &info));
        CHECK(info.source_rate == rate);
        CHECK(info.data_offset == 44U && info.data_bytes == pcm_bytes);
        unsigned char stereo[1024];
        sink_t output = {stereo, 0U, sizeof(stereo)};
        size_t samples = 0U;
        CHECK(ykv_wav_play_blocks(full, length, sink, &output, decode,
                                  sizeof(decode), &samples));
        CHECK(samples == 3U * 48000U / rate);
        CHECK(output.used == samples * 8U);
        if (output.used == samples * 8U) {
            CHECK(sample_word(stereo) == 0x12340000U);
            CHECK(sample_word(stereo + 4) == 0x12340000U);
        }
        free(full); full = NULL;

        full = (uint8_t *)malloc(length);
        ykv_wav_write_header(full, (uint32_t)pcm_bytes);
        full[22] = (uint8_t)channels;
        full[23] = (uint8_t)(channels >> 8);
        full[24] = (uint8_t)rate; full[25] = (uint8_t)(rate >> 8);
        full[26] = (uint8_t)(rate >> 16); full[27] = (uint8_t)(rate >> 24);
        put32(full + 28, rate * channels * 2U);
        full[32] = (uint8_t)(channels * 2U);
        const size_t step = 2U * channels;
        CHECK(!ykv_wav_parse(full, length - step, &info));
        free(full); full = NULL;
        /* Exercise an all-stereo left/right distinction separately below. */
    }
    uint8_t stereo_wav[YKV_WAV_HEADER_BYTES + 4U] = {0};
    ykv_wav_write_header(stereo_wav, 4U);
    stereo_wav[22] = 2;
    put32(stereo_wav + 28, 64000U);
    stereo_wav[32] = 4;
    stereo_wav[44] = 0x34; stereo_wav[45] = 0x12;
    stereo_wav[46] = 0x78; stereo_wav[47] = 0x56;
    unsigned char converted[96];
    sink_t stereo_sink = {converted, 0U, sizeof(converted)};
    size_t stereo_samples = 0U;
    CHECK(ykv_wav_play_blocks(stereo_wav, sizeof(stereo_wav), sink, &stereo_sink,
                              decode, sizeof(decode), &stereo_samples));
    /* 16 kHz input is repeated three times at the 48 kHz I2S rate. */
    CHECK(stereo_samples == 3U && stereo_sink.used == 24U);
    if (stereo_sink.used == 24U) {
        for (size_t repeat = 0; repeat < 3U; ++repeat) {
            CHECK(sample_word(converted + repeat * 8U) == 0x12340000U);
            CHECK(sample_word(converted + repeat * 8U + 4U) == 0x56780000U);
        }
    }

    /* fmt is not required to be the first chunk. A 16-byte fmt payload at
     * offset 20 and stereo data after it must retain the right channel. */
    uint8_t chunked[64] = {0};
    memcpy(chunked, "RIFF", 4U);
    put32(chunked + 4U, 48U);
    memcpy(chunked + 8U, "WAVEJUNK", 8U);
    put32(chunked + 16U, 0U);
    memcpy(chunked + 20U, "fmt ", 4U);
    put32(chunked + 24U, 16U);
    chunked[28] = 1U;
    chunked[30] = 2U;
    put32(chunked + 32U, 16000U);
    put32(chunked + 36U, 64000U);
    chunked[40] = 4U;
    chunked[42] = 16U;
    memcpy(chunked + 44U, "data", 4U);
    put32(chunked + 48U, 4U);
    chunked[52] = 0x34U; chunked[53] = 0x12U;
    chunked[54] = 0x78U; chunked[55] = 0x56U;
    ykv_wav_info_t chunked_info;
    CHECK(ykv_wav_parse(chunked, 56U, &chunked_info));
    CHECK(chunked_info.fmt_offset == 20U && chunked_info.data_offset == 52U);
    memset(converted, 0, sizeof(converted));
    stereo_sink.used = 0U;
    CHECK(ykv_wav_play_blocks(chunked, 56U, sink, &stereo_sink,
                              decode, sizeof(decode), &stereo_samples));
    CHECK(stereo_samples == 3U && stereo_sink.used == 24U);
    if (stereo_sink.used == 24U) {
        CHECK(sample_word(converted) == 0x12340000U);
        CHECK(sample_word(converted + 4U) == 0x56780000U);
        CHECK(sample_word(converted + 16U) == 0x12340000U);
        CHECK(sample_word(converted + 20U) == 0x56780000U);
    }
}

static uint8_t *make_rate_wav(unsigned rate, unsigned channels, size_t frames,
                              const int16_t *left, const int16_t *right)
{
    const size_t pcm = frames * channels * 2U;
    uint8_t *wav = (uint8_t *)calloc(1U, YKV_WAV_HEADER_BYTES + pcm);
    if (wav == NULL) return NULL;
    ykv_wav_write_header(wav, (uint32_t)pcm);
    wav[22] = (uint8_t)channels;
    wav[23] = (uint8_t)(channels >> 8);
    wav[24] = (uint8_t)rate;
    wav[25] = (uint8_t)(rate >> 8);
    wav[26] = (uint8_t)(rate >> 16);
    wav[27] = (uint8_t)(rate >> 24);
    put32(wav + 28, rate * channels * 2U);
    wav[32] = (uint8_t)(channels * 2U);
    for (size_t i = 0; i < frames; ++i) {
        wav[44 + i * channels * 2U] = (uint8_t)left[i];
        wav[44 + i * channels * 2U + 1] = (uint8_t)((uint16_t)left[i] >> 8);
        if (channels == 2U) {
            wav[44 + i * 4U + 2U] = (uint8_t)right[i];
            wav[44 + i * 4U + 3U] = (uint8_t)((uint16_t)right[i] >> 8);
        }
    }
    return wav;
}

static void test_wav_general_rate(void)
{
    /* 22.05 kHz is the TTS rate of the configured piper voice. It does not
     * divide 48 kHz, so the decoder uses linear interpolation; the streaming
     * and whole-buffer decoders must produce identical 48 kHz frames. */
    uint8_t decode[64];
    int16_t left[2205], right[2205];
    for (size_t i = 0; i < 2205U; ++i) {
        left[i] = (int16_t)(i * 7U);
        right[i] = (int16_t)(-((int)i * 5));
    }
    uint8_t *wav = make_rate_wav(22050U, 1U, 2205U, left, right);
    CHECK(wav != NULL);
    if (wav != NULL) {
        const size_t length = YKV_WAV_HEADER_BYTES + 2205U * 2U;
        ykv_wav_info_t info;
        CHECK(ykv_wav_parse(wav, length, &info));
        CHECK(info.source_rate == 22050U && info.data_bytes == 2205U * 2U);
    }
    uint8_t *stereo = make_rate_wav(22050U, 2U, 2205U, left, right);
    CHECK(stereo != NULL);
    if (wav != NULL && stereo != NULL) {
        const size_t length = YKV_WAV_HEADER_BYTES + 2205U * 2U;
        const size_t slength = YKV_WAV_HEADER_BYTES + 2205U * 4U;
        unsigned char *expected = (unsigned char *)malloc(4800U * 8U + 64U);
        unsigned char *streamed = (unsigned char *)malloc(4800U * 8U + 64U);
        CHECK(expected != NULL && streamed != NULL);
        if (expected != NULL && streamed != NULL) {
            sink_t expected_sink = {expected, 0U, 4800U * 8U + 64U};
            sink_t streamed_sink = {streamed, 0U, 4800U * 8U + 64U};
            size_t expected_samples = 0U, streamed_samples = 0U;
            CHECK(ykv_wav_play_blocks(wav, length, sink, &expected_sink, decode,
                                      sizeof(decode), &expected_samples));
            /* 2205 source frames at 22.05 kHz = 100 ms -> 4798 whole 48 kHz
             * output frames (last interval is incomplete, as in a streaming
             * decoder that has no look-ahead). */
            CHECK(expected_samples == 4798U);
            uint8_t spike[64];
            ykv_wav_stream_t stream;
            CHECK(ykv_wav_stream_init(&stream, (uint32_t)length, spike, sizeof(spike)));
            const size_t steps[] = {1U, 2U, 3U, 5U, 7U, 11U, 13U, 17U, 64U, 257U};
            size_t position = 0U, step = 0U;
            bool fed = true;
            while (position < length && fed) {
                size_t take = steps[step++ % (sizeof(steps) / sizeof(steps[0]))];
                if (take > length - position) take = length - position;
                fed = ykv_wav_stream_feed(&stream, wav + position, take, sink,
                                          &streamed_sink);
                position += take;
            }
            CHECK(fed);
            CHECK(ykv_wav_stream_finish(&stream, sink, &streamed_sink,
                                        &streamed_samples));
            CHECK(streamed_samples == expected_samples &&
                  streamed_sink.used == expected_sink.used &&
                  memcmp(streamed, expected, expected_sink.used) == 0);
            /* First interpolated frame sits at source position 0 (0,0); the
             * next 48 kHz slot is 1/2.17687 of the way to sample 1. */
            CHECK(sample_word(expected) == 0U);
            CHECK((int32_t)sample_word(expected + 8U) != 0x7U << 24);
            /* Stereo at 22.05 kHz keeps independent channels. */
            sink_t stereo_sink = {streamed, 0U, 4800U * 8U + 64U};
            size_t stereo_samples = 0U;
            CHECK(ykv_wav_play_blocks(stereo, slength, sink, &stereo_sink, decode,
                                      sizeof(decode), &stereo_samples));
            CHECK(stereo_samples == expected_samples);
            CHECK((uint16_t)sample_word(stereo_sink.bytes) == 0U);
        }
        free(expected);
        free(streamed);
    }
    free(wav);
    free(stereo);

    /* 8 kHz and 96 kHz extremes are accepted; the unsupported 4 kHz and the
     * 8.0005 kHz-style odd rates inside the range still parse, but 4 kHz is
     * rejected and 44.1 kHz works. */
    int16_t one[2] = {1000, 1000};
    uint8_t *w8 = make_rate_wav(8000U, 1U, 2U, one, one);
    uint8_t *w44 = make_rate_wav(44100U, 1U, 2U, one, one);
    uint8_t *w96 = make_rate_wav(96000U, 1U, 2U, one, one);
    uint8_t *w4 = make_rate_wav(4000U, 1U, 2U, one, one);
    uint8_t *w192 = make_rate_wav(192000U, 1U, 2U, one, one);
    ykv_wav_info_t info;
    unsigned char dump[256];
    sink_t dump_sink = {dump, 0U, sizeof(dump)};
    size_t samples = 0U;
    CHECK(w8 != NULL && ykv_wav_parse(w8, YKV_WAV_HEADER_BYTES + 4U, &info));
    CHECK(w44 != NULL && ykv_wav_parse(w44, YKV_WAV_HEADER_BYTES + 4U, &info));
    CHECK(w96 != NULL && ykv_wav_parse(w96, YKV_WAV_HEADER_BYTES + 4U, &info));
    CHECK(w4 != NULL && !ykv_wav_parse(w4, YKV_WAV_HEADER_BYTES + 4U, &info));
    CHECK(w192 != NULL && !ykv_wav_parse(w192, YKV_WAV_HEADER_BYTES + 4U, &info));
    if (w44 != NULL) {
        dump_sink.used = 0U; samples = 0U;
        CHECK(ykv_wav_play_blocks(w44, YKV_WAV_HEADER_BYTES + 4U, sink,
                                  &dump_sink, decode, sizeof(decode), &samples));
        CHECK(samples == 2U && dump_sink.used == 16U);
        ykv_wav_stream_t stream;
        CHECK(ykv_wav_stream_init(&stream, YKV_WAV_HEADER_BYTES + 4U, decode,
                                  sizeof(decode)));
        dump_sink.used = 0U; samples = 0U;
        CHECK(ykv_wav_stream_feed(&stream, w44, YKV_WAV_HEADER_BYTES + 4U, sink,
                                  &dump_sink));
        CHECK(ykv_wav_stream_finish(&stream, sink, &dump_sink, &samples));
        CHECK(samples == 2U && dump_sink.used == 16U);
    }
    free(w8); free(w44); free(w96); free(w4); free(w192);
}

static void test_wav_rejection(void)
{
    uint8_t wav[48];
    ykv_wav_write_header(wav, 4U);
    wav[44] = 1; wav[45] = 0; wav[46] = 2; wav[47] = 0;
    ykv_wav_info_t info;
    CHECK(ykv_wav_parse(wav, sizeof(wav), &info));
    /* 192 kHz is outside the accepted 8-96 kHz range even with a consistent
     * byte rate; the decoder rejects it instead of playing at wrong pitch. */
    wav[24] = 0; wav[25] = 0xee; wav[26] = 2; wav[27] = 0;
    put32(wav + 28, 192000U * 2U);
    CHECK(!ykv_wav_parse(wav, sizeof(wav), &info));
    wav[24] = 0x40; wav[25] = 0x1f; wav[26] = 0; wav[27] = 0; /* 8 kHz */
    put32(wav + 28, 8000U * 2U);
    CHECK(ykv_wav_parse(wav, sizeof(wav), &info));
    ykv_wav_write_header(wav, 4U);
    wav[34] = 24;
    CHECK(!ykv_wav_parse(wav, sizeof(wav), &info));
    ykv_wav_write_header(wav, 4U);
    wav[40] = 3;
    CHECK(!ykv_wav_parse(wav, sizeof(wav), &info));
    ykv_wav_write_header(wav, 4U);
    put32(wav + 4, 0xffffffffU);
    CHECK(!ykv_wav_parse(wav, sizeof(wav), &info));
    uint8_t decode[8]; unsigned char output[16];
    sink_t out = {output, 0, sizeof(output)};
    size_t samples;
    ykv_wav_write_header(wav, 4U);
    CHECK(!ykv_wav_play_blocks(wav, sizeof(wav), sink, &out, decode, 15U, &samples));
}

static void test_json(void)
{
    char output[4096];
    const char llm[] = "{\"model\":\"model\",\"messages\":[{\"role\":\"user\",\"content\":\"Merhaba d\u00fcnya\"}],\"stream\":true}";
    const size_t n = ykv_json_write_llm_request("model", NULL, "Merhaba d\u00fcnya", NULL, 0U,
                                                output, sizeof(output));
    CHECK(n == strlen(llm));
    CHECK(n != 0U && memcmp(output, llm, n + 1U) == 0);
    /* An empty or NULL system prompt sends no system message. */
    const size_t empty_system = ykv_json_write_llm_request(
        "model", "", "Merhaba d\u00fcnya", NULL, 0U, output, sizeof(output));
    CHECK(empty_system == strlen(llm));
    CHECK(empty_system != 0U && memcmp(output, llm, empty_system + 1U) == 0);
    /* A non-empty system prompt is a leading system-role message; the user
     * message (the panel input or the STT transcript) stays unchanged. */
    const char with_system[] =
        "{\"model\":\"model\",\"messages\":["
        "{\"role\":\"system\",\"content\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\"},"
        "{\"role\":\"user\",\"content\":\"Merhaba\"}],\"stream\":true}";
    const size_t sys_n = ykv_json_write_llm_request(
        "model", "K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.", "Merhaba", NULL, 0U,
        output, sizeof(output));
    CHECK(sys_n == strlen(with_system));
    CHECK(sys_n != 0U && memcmp(output, with_system, sys_n + 1U) == 0);
    /* A system prompt needing JSON escapes and newlines must round-trip. */
    const size_t escaped_n = ykv_json_write_llm_request(
        "model", "Sat\u0131r 1\n\"al\u0131nt\u0131\"", "Merhaba", NULL, 0U,
        output, sizeof(output));
    CHECK(escaped_n != 0U);
    CHECK(strstr(output, "\"role\":\"system\",\"content\":\"Sat\u0131r 1\\n\\\"al\u0131nt\u0131\\\"\"") != NULL);
    CHECK(strstr(output, "\"role\":\"user\",\"content\":\"Merhaba\"") != NULL);
    /* Invalid system prompts (bad UTF-8, C0 control) are rejected. There is no
     * fixed character limit: request buffers are sized from the heap/memory
     * budget via ykv_json_llm_request_size(). */
    CHECK(ykv_json_write_llm_request("model", "\xc0\x80", "Merhaba", NULL, 0U,
                                     output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", "a\x01" "b", "Merhaba", NULL, 0U,
                                     output, sizeof(output)) == 0U);
    const size_t needed = ykv_json_llm_request_size(
        "model", "K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.", "Merhaba", NULL, 0U);
    CHECK(needed == strlen(with_system) + 1U);
    CHECK(ykv_json_write_llm_request("model", "K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.",
                                     "Merhaba", NULL, 0U, output, needed) == needed - 1U);
    CHECK(ykv_json_write_llm_request("model", "K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.",
                                     "Merhaba", NULL, 0U, output, needed - 1U) == 0U);
    char *long_prompt = (char *)malloc(3001U);
    CHECK(long_prompt != NULL);
    if (long_prompt != NULL) {
        memset(long_prompt, 's', 3000U);
        long_prompt[3000] = '\0';
        const size_t long_needed = ykv_json_llm_request_size(
            "model", long_prompt, "Merhaba", NULL, 0U);
        char *long_output = (char *)malloc(long_needed);
        CHECK(long_needed > 0U && long_output != NULL);
        if (long_output != NULL) {
            CHECK(ykv_json_write_llm_request("model", long_prompt, "Merhaba", NULL, 0U,
                                             long_output, long_needed) == long_needed - 1U);
            CHECK(strstr(long_output, "\"role\":\"system\"") != NULL);
        }
        free(long_output);
        free(long_prompt);
    }
    CHECK(ykv_json_write_llm_request("model", NULL, "Merhaba", NULL, 0U, output, 8U) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "!!!", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "\xc0\x80", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "\xed\xa0\x80", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "\xe2\x82", NULL, 0U, output, sizeof(output)) == 0U);
    /* Extra request-body fields keep their JSON type: strings are escaped,
     * numbers/booleans/raw JSON are inserted verbatim. */
    const ykv_llm_test_extra_t extras[] = {
        {.name = "user", .value = "yankivo/esp32/main",
         .type = YKV_LLM_TEST_EXTRA_STRING},
        {.name = "max_completion_tokens", .value = "900",
         .type = YKV_LLM_TEST_EXTRA_NUMBER},
        {.name = "stream_options", .value = "{\"include_usage\":false}",
         .type = YKV_LLM_TEST_EXTRA_JSON},
    };
    const size_t extra_n = ykv_json_write_llm_request(
        "model", "Sistem", "Merhaba", extras, 3U, output, sizeof(output));
    CHECK(extra_n != 0U);
    CHECK(strstr(output, "\"user\":\"yankivo/esp32/main\"") != NULL);
    CHECK(strstr(output, "\"max_completion_tokens\":900") != NULL);
    CHECK(strstr(output, "\"stream_options\":{\"include_usage\":false}") != NULL);
    CHECK(strstr(output, "\"stream\":true") != NULL);
    CHECK(strstr(output, "\"role\":\"system\",\"content\":\"Sistem\"") != NULL);
    CHECK(strstr(output, "\"role\":\"user\",\"content\":\"Merhaba\"") != NULL);
    /* Escaping in model/name/value matches the prior cJSON writer, and an
     * unknown extra type makes both size and write fail. */
    const ykv_llm_test_extra_t escaped_extra[] = {
        {.name = "note", .value = "a\"b\\c\n\t\b\f",
         .type = YKV_LLM_TEST_EXTRA_STRING},
    };
    const size_t escaped_extra_n = ykv_json_write_llm_request(
        "model", "Sistem", "Merhaba", escaped_extra, 1U, output, sizeof(output));
    CHECK(escaped_extra_n != 0U);
    CHECK(strstr(output, "\"note\":\"a\\\"b\\\\c\\n\\t\\b\\f\"") != NULL);
    ykv_llm_test_extra_t bad_extra = {.name = "x", .value = "1",
                                      .type = (uint8_t)(YKV_LLM_TEST_EXTRA_JSON + 1U)};
    CHECK(ykv_json_llm_request_size("model", NULL, "Merhaba", &bad_extra, 1U) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "Merhaba", &bad_extra, 1U,
                                     output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", NULL, "Merhaba", NULL, 1U, output,
                                     sizeof(output)) == 0U);
    const char good[] = "{\"text\":\"Ses kayd\u0131\"}";
    CHECK(ykv_json_extract_stt_text(good, sizeof(good) - 1U, output, sizeof(output)));
    CHECK(strcmp(output, "Ses kayd\u0131") == 0);
    /* Generic transcript hygiene keeps printable text and punctuation intact:
     * brackets, Markdown, emoji and currency are not speech-provider policy. */
    const char rich[] =
        "{\"text\":\"(gen\u00e7 kad\u0131n) [test] {x} **kal\u0131n** \xf0\x9f\x8e\x89 "
        "\xe2\x82\xba 50% \\n\\t ikinci\u200b sat\u0131r\"}";
    CHECK(ykv_json_extract_stt_text(rich, sizeof(rich) - 1U, output, sizeof(output)));
    CHECK(strcmp(output,
                 "(gen\u00e7 kad\u0131n) [test] {x} **kal\u0131n** \xf0\x9f\x8e\x89 "
                 "\xe2\x82\xba 50% ikinci sat\u0131r") == 0);
    const char broken[] = "{\"text\":\"ge\xff\xfe\xc3\xa7\"}";
    CHECK(ykv_json_extract_stt_text(broken, sizeof(broken) - 1U, output,
                                    sizeof(output)));
    CHECK(strcmp(output, "ge\xc3\xa7") == 0);
    const char control_only[] =
        "{\"text\":\" \\t\\r\\n\\u0001\\u200b \"}";
    CHECK(!ykv_json_extract_stt_text(control_only, sizeof(control_only) - 1U,
                                     output, sizeof(output)));
    CHECK(output[0] == '\0');
    CHECK(!ykv_json_extract_stt_text(good, sizeof(good) - 1U, output, 4U));
    CHECK(output[0] == '\0');
    const char trailing[] = "{\"text\":\"a\"}x";
    CHECK(!ykv_json_extract_stt_text(trailing, sizeof(trailing) - 1U, output, sizeof(output)));
    const char answer[] = "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Yan\u0131t\"},\"finish_reason\":\"stop\"}]}";
    CHECK(ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, sizeof(output)));
    CHECK(strcmp(output, "Yan\u0131t") == 0);
    const char empty[] = "{\"choices\":[{\"message\":{\"content\":\"\"}}]}";
    CHECK(!ykv_json_extract_llm_answer(empty, sizeof(empty) - 1U, output, sizeof(output)));
    const char tool[] = "{\"choices\":[{\"message\":{\"content\":\"Yan\u0131t\",\"tool_calls\":[]}}]}";
    CHECK(!ykv_json_extract_llm_answer(tool, sizeof(tool) - 1U, output, sizeof(output)));
    const char multiple[] = "{\"choices\":[{\"message\":{\"content\":\"a\"}},{\"message\":{\"content\":\"b\"}}]}";
    CHECK(!ykv_json_extract_llm_answer(multiple, sizeof(multiple) - 1U, output, sizeof(output)));
    /* Capacity bounds the answer, not an arbitrary character cap. */
    CHECK(ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, sizeof(output)));
    CHECK(!ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, 3U));
    /* A long answer (over 2048 bytes) extracts intact when the buffer fits. */
    char *long_answer_json = (char *)malloc(4096U);
    CHECK(long_answer_json != NULL);
    if (long_answer_json != NULL) {
        const char *prefix = "{\"choices\":[{\"message\":{\"content\":\"";
        const size_t plen = strlen(prefix);
        memcpy(long_answer_json, prefix, plen);
        memset(long_answer_json + plen, 'a', 3000U);
        memcpy(long_answer_json + plen + 3000U, "\"}}]}", 5U);
        const size_t json_len = plen + 3000U + 5U;
        long_answer_json[json_len] = '\0';
        char *long_answer = (char *)malloc(3001U);
        CHECK(long_answer != NULL);
        if (long_answer != NULL) {
            CHECK(ykv_json_extract_llm_answer(long_answer_json, json_len, long_answer,
                                              3001U));
            CHECK(strlen(long_answer) == 3000U);
        }
        free(long_answer);
        free(long_answer_json);
    }

    /* Providers may stream SSE even with stream:false; auto handles both. */
    CHECK(ykv_json_extract_llm_answer_auto(answer, sizeof(answer) - 1U, output,
                                           sizeof(output)));
    CHECK(strcmp(output, "Yan\u0131t") == 0);
    const char sse[] =
        "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"Mer\"}}]}\r\n\r\n"
        "data:{\"choices\":[{\"delta\":{\"content\":\"haba\"},\"finish_reason\":\"stop\"}]}\n\n"
        "data: [DONE]\n\n";
    CHECK(ykv_json_extract_llm_answer_auto(sse, sizeof(sse) - 1U, output,
                                           sizeof(output)));
    CHECK(strcmp(output, "Merhaba") == 0);
    CHECK(ykv_json_extract_llm_sse_answer(sse, sizeof(sse) - 1U, output,
                                          sizeof(output)));
    CHECK(strcmp(output, "Merhaba") == 0);
    CHECK(!ykv_json_extract_llm_sse_answer(sse, sizeof(sse) - 1U, output, 3U));
    const char sse_truncated[] = "data: {\"choices\":[{\"delta\":{\"content\":\"abcd\"}}]}";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_truncated, sizeof(sse_truncated) - 1U,
                                           output, 4U));
    const char sse_tool[] =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0}]}}]}\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_tool, sizeof(sse_tool) - 1U,
                                           output, sizeof(output)));
    const char sse_bad[] = "data: not-json\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_bad, sizeof(sse_bad) - 1U,
                                           output, sizeof(output)));
    const char sse_empty[] = "data: [DONE]\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_empty, sizeof(sse_empty) - 1U,
                                           output, sizeof(output)));
}

typedef struct {
    char *output;
    size_t capacity;
    size_t used;
    size_t calls;
    size_t largest;
    size_t fail_after;
} stream_capture_t;

static bool stream_capture_sink(const void *data, size_t length, void *ctx)
{
    stream_capture_t *capture = (stream_capture_t *)ctx;
    if (capture == NULL) return false;
    if (capture->fail_after != 0U && capture->calls >= capture->fail_after) {
        return false;
    }
    if (length > capture->capacity - capture->used) return false;
    if (length != 0U) memcpy(capture->output + capture->used, data, length);
    capture->used += length;
    ++capture->calls;
    if (length > capture->largest) capture->largest = length;
    return true;
}

/* The stream writer used by LLM and TTS HTTP requests must emit byte-identical
 * JSON in bounded pieces, including escapes, Unicode and all extra types. */
static void test_stream_request_writer(void)
{
    const size_t prompt_length = 18606U;
    char *prompt = (char *)malloc(prompt_length + 1U);
    CHECK(prompt != NULL);
    if (prompt == NULL) return;
    for (size_t i = 0U; i < prompt_length; ++i) {
        const char c = (i % 5U == 0U) ? '"' : (i % 5U == 1U) ? '\\' :
                       (i % 5U == 2U) ? '\n' : (i % 5U == 3U) ? 'a' :
                       (char)0xc3;
        prompt[i] = c;
        if ((unsigned char)c == 0xc3U && i + 1U < prompt_length) {
            prompt[++i] = (char)0xa7;
        }
    }
    prompt[prompt_length] = '\0';
    const ykv_llm_test_extra_t extras[] = {
        {.name = "user", .value = "yankivo/esp32/main",
         .type = YKV_LLM_TEST_EXTRA_STRING},
        {.name = "max_completion_tokens", .value = "900",
         .type = YKV_LLM_TEST_EXTRA_NUMBER},
        {.name = "stream_options", .value = "{\"include_usage\":false}",
         .type = YKV_LLM_TEST_EXTRA_JSON},
        {.name = "note", .value = "q\"s\\t\n", .type = YKV_LLM_TEST_EXTRA_STRING},
    };
    const size_t llm_size = ykv_json_llm_request_size(
        "model", prompt, "Merhaba \"d\u00fcnya\"", extras, 4U);
    CHECK(llm_size > 0U);
    char *expected = (char *)malloc(llm_size);
    char *streamed = (char *)malloc(llm_size);
    CHECK(expected != NULL && streamed != NULL);
    if (expected != NULL && streamed != NULL) {
        const size_t written = ykv_json_write_llm_request(
            "model", prompt, "Merhaba \"d\u00fcnya\"", extras, 4U,
            expected, llm_size);
        CHECK(written == llm_size - 1U);
        stream_capture_t capture = {streamed, llm_size, 0U, 0U, 0U, 0U};
        const size_t streamed_n = ykv_json_stream_llm_request(
            "model", prompt, "Merhaba \"d\u00fcnya\"", extras, 4U,
            stream_capture_sink, &capture);
        CHECK(streamed_n == written);
        CHECK(capture.used == written);
        CHECK(capture.calls > 1U);
        CHECK(capture.largest <= 256U);
        CHECK(memcmp(streamed, expected, written) == 0);

        /* A failed sink aborts the stream and reports zero bytes; a sink that
         * refuses mid-prompt leaves partial output only in the test buffer. */
        stream_capture_t failing = {streamed, llm_size, 0U, 0U, 0U, 2U};
        CHECK(ykv_json_stream_llm_request(
                  "model", prompt, "Merhaba \"d\u00fcnya\"", extras, 4U,
                  stream_capture_sink, &failing) == 0U);
        CHECK(failing.calls == 2U);
        CHECK(failing.used < written);
    }
    free(expected);
    free(streamed);
    free(prompt);

    const size_t tts_size = ykv_json_tts_request_size(
        "tts", "voice", "Merhaba 1.234,56 \u00e7ok g\u00fczel", 105U,
        extras, 4U);
    CHECK(tts_size > 0U);
    char *tts_expected = (char *)malloc(tts_size);
    char *tts_streamed = (char *)malloc(tts_size);
    CHECK(tts_expected != NULL && tts_streamed != NULL);
    if (tts_expected != NULL && tts_streamed != NULL) {
        const size_t written = ykv_json_write_tts_request(
            "tts", "voice", "Merhaba 1.234,56 \u00e7ok g\u00fczel", 105U,
            extras, 4U, tts_expected, tts_size);
        CHECK(written == tts_size - 1U);
        stream_capture_t capture = {tts_streamed, tts_size, 0U, 0U, 0U, 0U};
        const size_t streamed_n = ykv_json_stream_tts_request(
            "tts", "voice", "Merhaba 1.234,56 \u00e7ok g\u00fczel", 105U,
            extras, 4U, stream_capture_sink, &capture);
        CHECK(streamed_n == written);
        CHECK(capture.used == written);
        CHECK(capture.largest <= 256U);
        CHECK(memcmp(tts_streamed, tts_expected, written) == 0);
    }
    free(tts_expected);
    free(tts_streamed);

    /* Invalid input never calls the sink; a null sink is rejected. */
    char small[64];
    stream_capture_t unused = {small, sizeof(small), 0U, 0U, 0U, 0U};
    CHECK(ykv_json_stream_llm_request("model", "\xc0\x80", "Merhaba", NULL, 0U,
                                      stream_capture_sink, &unused) == 0U);
    CHECK(unused.calls == 0U);
    CHECK(ykv_json_stream_tts_request("tts", "voice", "Merhaba", 49U, NULL, 0U,
                                      stream_capture_sink, &unused) == 0U);
    CHECK(ykv_json_stream_llm_request("model", NULL, "Merhaba", NULL, 0U,
                                      NULL, &unused) == 0U);
    CHECK(ykv_json_stream_tts_request("tts", "voice", "Merhaba", 100U, NULL, 0U,
                                      NULL, &unused) == 0U);
}

static void test_tts_and_multipart(void)
{
    char text[4096];
    const size_t tts_needed = ykv_json_tts_request_size(
        "tts", "voice", "Merhaba", 100U, NULL, 0U);
    CHECK(tts_needed > 0U && tts_needed <= sizeof(text));
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100, NULL, 0U,
                                     text, sizeof(text)) > 0U);
    CHECK(strstr(text,
                 "\"response_format\":\"pcm\",\"stream\":true") != NULL);
    CHECK(strstr(text, "\"stream_format\":\"sse\"") != NULL);
    CHECK(strstr(text, "\"speed\":1") != NULL);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100, NULL, 0U,
                                     text, tts_needed - 1U) == 0U);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 49, NULL, 0U,
                                     text, sizeof(text)) == 0U);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 201, NULL, 0U,
                                     text, sizeof(text)) == 0U);
    CHECK(ykv_json_write_tts_request("tts", "voice", "", 100, NULL, 0U,
                                     text, sizeof(text)) == 0U);
    /* cJSON-equivalent speed formatting across the 50..200 x100 range. */
    const char *expected_speeds[] = {
        "\"speed\":0.5", "\"speed\":0.55", "\"speed\":1", "\"speed\":1.05",
        "\"speed\":1.25", "\"speed\":1.5", "\"speed\":1.99", "\"speed\":2",
    };
    const unsigned speeds[] = {50U, 55U, 100U, 105U, 125U, 150U, 199U, 200U};
    for (size_t i = 0U; i < sizeof(speeds) / sizeof(speeds[0]); ++i) {
        const size_t speed_needed = ykv_json_tts_request_size(
            "tts", "voice", "Merhaba", speeds[i], NULL, 0U);
        CHECK(speed_needed > 0U);
        CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", speeds[i],
                                         NULL, 0U, text, speed_needed) ==
              speed_needed - 1U);
        CHECK(strstr(text, expected_speeds[i]) != NULL);
    }
    const ykv_llm_test_extra_t tts_extras[] = {
        {.name = "instructions", .value = "F\u0131s\u0131lda", .type = YKV_LLM_TEST_EXTRA_STRING},
        {.name = "seed", .value = "7", .type = YKV_LLM_TEST_EXTRA_NUMBER},
    };
    CHECK(ykv_json_tts_request_size("tts", "voice", "Merhaba", 100U,
                                    tts_extras, 2U) > tts_needed);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100,
                                     tts_extras, 2U, text, sizeof(text)) > 0U);
    CHECK(strstr(text, "\"instructions\":\"F\u0131s\u0131lda\"") != NULL);
    CHECK(strstr(text, "\"seed\":7") != NULL);
    /* Long TTS text is written when the caller sizes the buffer; there is no
     * fixed character limit in the protocol writer. */
    char *long_tts = (char *)malloc(10001U);
    CHECK(long_tts != NULL);
    if (long_tts != NULL) {
        memset(long_tts, 'a', 10000U);
        long_tts[10000] = '\0';
        const size_t long_needed = ykv_json_tts_request_size(
            "tts", "voice", long_tts, 100U, NULL, 0U);
        char *long_json = (char *)malloc(long_needed);
        CHECK(long_needed > 0U && long_json != NULL);
        if (long_json != NULL) {
            CHECK(ykv_json_write_tts_request("tts", "voice", long_tts, 100U, NULL, 0U,
                                             long_json, long_needed) == long_needed - 1U);
            CHECK(strlen(long_json) > 10000U);
        }
        free(long_json);
        free(long_tts);
    }
    unsigned char wav[32];
    memset(wav, 0xa5, sizeof(wav));
    unsigned char joined[1024];
    size_t total = 0;
    for (size_t i = 0; i < YKV_STT_MULTIPART_PARTS; ++i) {
        const size_t n = ykv_json_append_stt_part(joined + total, sizeof(joined) - total,
                                                  i, wav, sizeof(wav), "whisper", "tr");
        CHECK(n != 0U);
        total += n;
    }
    CHECK(contains(joined, total, "\r\n\r\n"));
    CHECK(contains(joined, total, "\xa5\xa5\xa5\xa5"));
    CHECK(contains(joined, total, "filename=\"turn.wav\""));
    /* The proxy streams the WAV separately: the fixed prefix (parts 0..2) and
     * trailer are all that is buffered while the audio is forwarded. */
    unsigned char prefix[1024];
    size_t prefix_total = 0U;
    for (size_t i = 0; i < 3U; ++i) {
        const size_t n = ykv_json_append_stt_part(prefix + prefix_total,
                                                  sizeof(prefix) - prefix_total,
                                                  i, NULL, 0U, "whisper", "tr");
        CHECK(n != 0U);
        prefix_total += n;
    }
    CHECK(contains(prefix, prefix_total, "name=\"model\"\r\n\r\nwhisper"));
    CHECK(contains(prefix, prefix_total, "name=\"language\"\r\n\r\ntr"));
    CHECK(contains(prefix, prefix_total, "filename=\"turn.wav\""));
    CHECK(prefix_total >= 4U &&
          memcmp(prefix + prefix_total - 4U, "\r\n\r\n", 4U) == 0);
    char ending[64];
    (void)snprintf(ending, sizeof(ending), "\r\n--%s--\r\n", ykv_stt_multipart_boundary);
    CHECK(total >= strlen(ending) && memcmp(joined + total - strlen(ending),
                                            ending, strlen(ending)) == 0);
    /* Extra text form fields are inserted before the file part. */
    const ykv_llm_test_extra_t stt_extras[] = {
        {.name = "prompt", .value = "Yankivo testi", .type = YKV_LLM_TEST_EXTRA_STRING},
        {.name = "timestamp_granularities[]", .value = "word",
         .type = YKV_LLM_TEST_EXTRA_STRING},
    };
    const size_t extra_parts = ykv_json_stt_part_count(2U);
    CHECK(extra_parts == YKV_STT_MULTIPART_PARTS + 2U);
    unsigned char extra_joined[2048];
    size_t extra_total = 0U;
    for (size_t i = 0U; i < extra_parts; ++i) {
        const size_t n = ykv_json_append_stt_part_ex(
            extra_joined + extra_total, sizeof(extra_joined) - extra_total, i,
            wav, sizeof(wav), "whisper", "tr", stt_extras, 2U);
        CHECK(n != 0U);
        extra_total += n;
    }
    CHECK(contains(extra_joined, extra_total, "name=\"prompt\"\r\n\r\nYankivo testi"));
    CHECK(contains(extra_joined, extra_total,
                   "name=\"timestamp_granularities[]\"\r\n\r\nword"));
    CHECK(extra_total > total);
    CHECK(contains(extra_joined, extra_total, "filename=\"turn.wav\""));
    CHECK(extra_total >= strlen(ending) &&
          memcmp(extra_joined + extra_total - strlen(ending), ending,
                 strlen(ending)) == 0);
    CHECK(ykv_json_append_stt_part(joined, 4U, 3U, wav, sizeof(wav), "whisper", "tr") == 0U);
}

static void test_wav_stream_chunked(void)
{
    uint8_t wav[44U + 8U] = {0};
    ykv_wav_write_header(wav, 8U);
    wav[44] = 0x34; wav[45] = 0x12;
    wav[46] = 0x78; wav[47] = 0x56;
    wav[48] = 0xbc; wav[49] = 0x9a;
    wav[50] = 0xf0; wav[51] = 0xde;
    unsigned char expected[256];
    unsigned char streamed[256];
    uint8_t spike[64];
    sink_t expected_sink = {expected, 0U, sizeof(expected)};
    sink_t streamed_sink = {streamed, 0U, sizeof(streamed)};
    size_t expected_samples = 0U, streamed_samples = 0U;
    CHECK(ykv_wav_play_blocks(wav, sizeof(wav), sink, &expected_sink,
                              spike, sizeof(spike), &expected_samples));
    CHECK(expected_samples == 12U && expected_sink.used == 96U);

    ykv_wav_stream_t stream;
    /* 15-byte decode capacity forces sink calls across feed boundaries. */
    CHECK(ykv_wav_stream_init(&stream, (uint32_t)sizeof(wav), spike, 15U));
    const size_t steps[] = {1U, 2U, 3U, 5U, 7U, 9U, 11U, 13U};
    size_t position = 0U, step = 0U;
    while (position < sizeof(wav)) {
        size_t take = steps[step++ % (sizeof(steps) / sizeof(steps[0]))];
        if (take > sizeof(wav) - position) take = sizeof(wav) - position;
        CHECK(ykv_wav_stream_feed(&stream, wav + position, take, sink, &streamed_sink));
        position += take;
    }
    CHECK(ykv_wav_stream_finish(&stream, sink, &streamed_sink, &streamed_samples));
    CHECK(streamed_samples == expected_samples &&
          streamed_sink.used == expected_sink.used &&
          memcmp(expected, streamed, expected_sink.used) == 0);

    unsigned char short_wav[YKV_WAV_HEADER_BYTES + 3U] = {0};
    ykv_wav_write_header(short_wav, 4U);
    streamed_sink.used = 0U;
    CHECK(ykv_wav_stream_init(&stream, (uint32_t)sizeof(short_wav), spike, sizeof(spike)));
    CHECK(!ykv_wav_stream_feed(&stream, short_wav, sizeof(short_wav), sink, &streamed_sink));
    CHECK(!ykv_wav_stream_finish(&stream, sink, &streamed_sink, &streamed_samples));
    CHECK(streamed_samples == 0U);
}

static void test_wav_stream_unknown_size(void)
{
    /* Streaming TTS headers write 0xFFFFFFFF for the RIFF and data sizes.
     * The whole-buffer parser still rejects them, but the incremental player
     * must accept the data chunk up to EOF. */
    static const uint8_t pcm[12] = {0x34, 0x12, 0x78, 0x56, 0xbc, 0x9a,
                                    0xf0, 0xde, 0x11, 0x22, 0x33, 0x44};
    uint8_t wav[44U + sizeof(pcm)];
    ykv_wav_write_header(wav, (uint32_t)sizeof(pcm));
    memcpy(wav + 44U, pcm, sizeof(pcm));
    unsigned char expected[256];
    unsigned char streamed[256];
    uint8_t spike[64];
    sink_t expected_sink = {expected, 0U, sizeof(expected)};
    sink_t streamed_sink = {streamed, 0U, sizeof(streamed)};
    size_t expected_samples = 0U, streamed_samples = 0U;
    CHECK(ykv_wav_play_blocks(wav, sizeof(wav), sink, &expected_sink,
                              spike, sizeof(spike), &expected_samples));

    uint8_t header[YKV_WAV_HEADER_BYTES];
    ykv_wav_write_streaming_header(header);
    CHECK(header[4] == 0xffU && header[40] == 0xffU);
    uint8_t stream_wav[44U + sizeof(pcm)];
    memcpy(stream_wav, header, 44U);
    memcpy(stream_wav + 44U, pcm, sizeof(pcm));
    ykv_wav_stream_t stream;
    CHECK(ykv_wav_stream_init_unknown(&stream, spike, 15U));
    CHECK(ykv_wav_stream_feed(&stream, stream_wav, 43U, sink, &streamed_sink));
    CHECK(ykv_wav_stream_feed(&stream, stream_wav + 43U, 1U, sink, &streamed_sink));
    CHECK(ykv_wav_stream_feed(&stream, stream_wav + 44U, sizeof(pcm), sink,
                              &streamed_sink));
    CHECK(ykv_wav_stream_finish(&stream, sink, &streamed_sink, &streamed_samples));
    CHECK(streamed_samples == expected_samples &&
          streamed_sink.used == expected_sink.used &&
          memcmp(expected, streamed, expected_sink.used) == 0);

    /* An unknown-size stream with a half sample at EOF is rejected. */
    uint8_t odd[44U + sizeof(pcm) + 1U];
    memcpy(odd, header, 44U);
    memcpy(odd + 44U, pcm, sizeof(pcm));
    odd[44U + sizeof(pcm)] = 0x55U;
    streamed_sink.used = 0U;
    CHECK(ykv_wav_stream_init_unknown(&stream, spike, sizeof(spike)));
    CHECK(ykv_wav_stream_feed(&stream, odd, sizeof(odd), sink, &streamed_sink));
    CHECK(!ykv_wav_stream_finish(&stream, sink, &streamed_sink, &streamed_samples));

    /* A data-less streaming header must fail. */
    streamed_sink.used = 0U;
    CHECK(ykv_wav_stream_init_unknown(&stream, spike, sizeof(spike)));
    CHECK(ykv_wav_stream_feed(&stream, header, sizeof(header), sink, &streamed_sink));
    CHECK(!ykv_wav_stream_finish(&stream, sink, &streamed_sink, &streamed_samples));
}

static void test_wav_stream_playback_gain(void)
{
    /* Unity gain stays bit-identical; 200% doubles, 50% halves, and the
     * result saturates to the signed 16-bit range at both ends. */
    static const int16_t source[4] = {1000, -1000, 30000, -32768};
    uint8_t wav[44U + sizeof(source)];
    ykv_wav_write_header(wav, (uint32_t)sizeof(source));
    for (size_t i = 0; i < 4U; ++i) {
        wav[44U + 2U * i] = (uint8_t)((uint16_t)source[i] & 0xffU);
        wav[44U + 2U * i + 1U] = (uint8_t)((uint16_t)source[i] >> 8);
    }
    unsigned char pcm[256];
    uint8_t spike[64];
    sink_t output;
    size_t samples = 0U;
    ykv_wav_stream_t stream;
    static const struct {
        uint16_t percent;
        int32_t expected[4];
    } cases[] = {
        {100U, {1000, -1000, 30000, -32768}},
        {200U, {2000, -2000, 32767, -32768}},
        {50U, {500, -500, 15000, -16384}},
        {150U, {1500, -1500, 32767, -32768}},
    };
    for (size_t c = 0U; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        output.bytes = pcm;
        output.used = 0U;
        output.capacity = sizeof(pcm);
        samples = 0U;
        CHECK(ykv_wav_stream_init_gain(&stream, (uint32_t)sizeof(wav),
                                       spike, sizeof(spike),
                                       cases[c].percent));
        CHECK(stream.gain_q16 ==
              (((uint32_t)cases[c].percent << 16) / 100U));
        CHECK(ykv_wav_stream_feed(&stream, wav, sizeof(wav), sink, &output));
        CHECK(ykv_wav_stream_finish(&stream, sink, &output, &samples));
        /* 16 kHz mono repeats three times per input frame to 48 kHz. */
        CHECK(samples == 12U && output.used == 96U);
        for (size_t i = 0U; i < 4U && output.used == 96U; ++i) {
            const int32_t expected = cases[c].expected[i];
            for (size_t r = 0U; r < 3U; ++r) {
                const size_t offset = (i * 3U + r) * 8U;
                const int16_t left = (int16_t)((uint16_t)pcm[offset + 2U] |
                    ((uint16_t)pcm[offset + 3U] << 8));
                const int16_t right = (int16_t)((uint16_t)pcm[offset + 6U] |
                    ((uint16_t)pcm[offset + 7U] << 8));
                CHECK(left == expected && right == expected);
            }
        }
    }
    /* Unknown-length streaming accepts the gain too, and invalid values are
     * rejected rather than silently clamped. */
    uint8_t header[YKV_WAV_HEADER_BYTES];
    ykv_wav_write_streaming_header(header);
    uint8_t stream_wav[44U + sizeof(source)];
    memcpy(stream_wav, header, 44U);
    memcpy(stream_wav + 44U, wav + 44U, sizeof(source));
    output.bytes = pcm;
    output.used = 0U;
    output.capacity = sizeof(pcm);
    samples = 0U;
    CHECK(ykv_wav_stream_init_unknown_gain(&stream, spike, sizeof(spike), 200U));
    CHECK(ykv_wav_stream_feed(&stream, stream_wav, sizeof(stream_wav), sink,
                              &output));
    CHECK(ykv_wav_stream_finish(&stream, sink, &output, &samples));
    CHECK(samples == 12U && output.used == 96U);
    CHECK((int16_t)((uint16_t)pcm[2] | ((uint16_t)pcm[3] << 8)) == 2000);
    CHECK(!ykv_wav_stream_init_gain(&stream, (uint32_t)sizeof(wav), spike,
                                    sizeof(spike), 49U));
    CHECK(!ykv_wav_stream_init_gain(&stream, (uint32_t)sizeof(wav), spike,
                                    sizeof(spike), 401U));
    CHECK(!ykv_wav_stream_init_unknown_gain(&stream, spike, sizeof(spike), 0U));
    CHECK(output.used == 96U);
}

static void test_wake_tone_render(void)
{
    /* The wake cue is a fixed 120 ms flash-resident 48 kHz mono S16 chime,
     * emitted as twelve 10 ms stereo 32-bit I2S blocks. */
    CHECK(YKV_WAKE_TONE_RATE == 48000U);
    CHECK(YKV_WAKE_TONE_BLOCK_FRAMES == 480U);
    CHECK(YKV_WAKE_TONE_BLOCKS == 12U);
    CHECK(YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES == 3840U);
    CHECK(ykv_wake_tone_pcm_frames ==
          (size_t)YKV_WAKE_TONE_BLOCKS * YKV_WAKE_TONE_BLOCK_FRAMES);
    CHECK(ykv_wake_tone_pcm[0] == 0);
    CHECK(ykv_wake_tone_pcm[ykv_wake_tone_pcm_frames - 1U] == 0);
    int peak = 0;
    bool non_silent = false;
    for (size_t i = 0U; i < ykv_wake_tone_pcm_frames; ++i) {
        const int value = ykv_wake_tone_pcm[i];
        const int magnitude = value < 0 ? -value : value;
        if (magnitude > peak) peak = magnitude;
        if (value != 0) non_silent = true;
    }
    CHECK(non_silent);
    CHECK(peak > 8000 && peak < 12000);

    /* Each S16 sample is placed in the two most-significant bytes of both
     * 32-bit lanes, matching the Voice HAT playback format. */
    const int16_t source[YKV_WAKE_TONE_BLOCK_FRAMES] = {
        [0] = (int16_t)0x1234, [1] = (int16_t)0x8001,
        [YKV_WAKE_TONE_BLOCK_FRAMES - 1U] = (int16_t)-2,
    };
    uint8_t block[YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES];
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES, 0U,
                                     block, sizeof(block)) == sizeof(block));
    for (size_t i = 0U; i < YKV_WAKE_TONE_BLOCK_FRAMES; ++i) {
        const uint16_t bits = (uint16_t)source[i];
        for (unsigned channel = 0U; channel < 2U; ++channel) {
            const size_t offset = (i * 2U + channel) * 4U;
            if (block[offset] != 0U || block[offset + 1U] != 0U ||
                block[offset + 2U] != (uint8_t)bits ||
                block[offset + 3U] != (uint8_t)(bits >> 8)) {
                CHECK(false);
            }
        }
    }

    /* Real data renders all twelve full blocks consecutively, with the last
     * source frame landing in the final block. */
    size_t rendered_total = 0U;
    for (size_t frame = 0U; frame < ykv_wake_tone_pcm_frames;
         frame += YKV_WAKE_TONE_BLOCK_FRAMES) {
        const size_t rendered = ykv_wake_tone_render_block(
            ykv_wake_tone_pcm, ykv_wake_tone_pcm_frames, frame, block,
            sizeof(block));
        CHECK(rendered == sizeof(block));
        rendered_total += rendered;
        const int16_t last = (int16_t)((uint16_t)block[sizeof(block) - 6U] |
                                       ((uint16_t)block[sizeof(block) - 5U] << 8));
        CHECK(last == ykv_wake_tone_pcm[frame + YKV_WAKE_TONE_BLOCK_FRAMES - 1U]);
    }
    CHECK(rendered_total ==
          (size_t)YKV_WAKE_TONE_BLOCKS * YKV_WAKE_TONE_BLOCK_OUTPUT_BYTES);

    /* Invalid pointers, short buffers, a partial final block and out-of-range
     * starts fail without producing an I2S block. */
    CHECK(ykv_wake_tone_render_block(NULL, YKV_WAKE_TONE_BLOCK_FRAMES, 0U,
                                     block, sizeof(block)) == 0U);
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES, 0U,
                                     NULL, sizeof(block)) == 0U);
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES, 0U,
                                     block, sizeof(block) - 1U) == 0U);
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES - 1U,
                                     0U, block, sizeof(block)) == 0U);
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES,
                                     1U, block, sizeof(block)) == 0U);
    CHECK(ykv_wake_tone_render_block(source, YKV_WAKE_TONE_BLOCK_FRAMES,
                                     YKV_WAKE_TONE_BLOCK_FRAMES, block,
                                     sizeof(block)) == 0U);
}

static void test_thinking_loop_render(void)
{
    /* Gain ramp is silent at frame 0 and reaches unity at the fade length. */
    CHECK(ykv_thinking_gain_q16(0U, 4000U) == 0U);
    CHECK(ykv_thinking_gain_q16(4000U, 4000U) == (1U << 16));
    CHECK(ykv_thinking_gain_q16(9000U, 4000U) == (1U << 16));
    CHECK(ykv_thinking_gain_q16(1U, 4U) == (1U << 14));

    /* 80 source frames at 8 kHz become a 10 ms 48 kHz stereo 32-bit block:
     * each frame repeated 6 times, sample in the two MSBs of each lane. */
    int16_t frames[YKV_THINKING_BLOCK_SOURCE_FRAMES];
    for (size_t i = 0U; i < YKV_THINKING_BLOCK_SOURCE_FRAMES; ++i) {
        frames[i] = (int16_t)(i * 100 - 2000);
    }
    uint8_t block[YKV_THINKING_BLOCK_OUTPUT_BYTES];
    CHECK(ykv_thinking_render_block(frames, sizeof(frames) / sizeof(frames[0]),
                                    frames, sizeof(frames) / sizeof(frames[0]),
                                    1U << 16, block, sizeof(block)) ==
          sizeof(block));
    bool layout_ok = true;
    for (size_t i = 0U; i < YKV_THINKING_BLOCK_SOURCE_FRAMES; ++i) {
        const uint16_t bits = (uint16_t)frames[i];
        for (unsigned r = 0U; r < 6U; ++r) {
            const size_t offset = (i * 6U + r) * 8U;
            if (block[offset] != 0U || block[offset + 1U] != 0U ||
                block[offset + 2U] != (uint8_t)bits ||
                block[offset + 3U] != (uint8_t)(bits >> 8) ||
                block[offset + 4U] != 0U || block[offset + 5U] != 0U ||
                block[offset + 6U] != (uint8_t)bits ||
                block[offset + 7U] != (uint8_t)(bits >> 8)) {
                layout_ok = false;
            }
        }
    }
    CHECK(layout_ok);

    /* Half gain halves the sample; a too-small buffer or oversized block fails. */
    CHECK(ykv_thinking_render_block(frames, YKV_THINKING_BLOCK_SOURCE_FRAMES,
                                    frames, 1U, 1U << 15, block, sizeof(block)) ==
          48U);
    CHECK((int16_t)((uint16_t)block[6] | ((uint16_t)block[7] << 8)) == -1000);
    const int16_t one = 100;
    CHECK(ykv_thinking_render_block(frames, YKV_THINKING_BLOCK_SOURCE_FRAMES,
                                    &one, 1U, 1U << 16, block, sizeof(block)) == 48U);
    CHECK(ykv_thinking_render_block(frames, YKV_THINKING_BLOCK_SOURCE_FRAMES,
                                    frames, 1U, 1U << 16, block, 47U) == 0U);
    CHECK(ykv_thinking_render_block(frames, YKV_THINKING_BLOCK_SOURCE_FRAMES,
                                    frames, YKV_THINKING_BLOCK_SOURCE_FRAMES + 1U,
                                    1U << 16, block, sizeof(block)) == 0U);

    /* Heartbeat cycle: prompt + silent gap; edge taper rises at the head,
     * falls to zero at the last prompt frame, and is silent inside the gap. */
    CHECK(ykv_thinking_cycle_frames(1000U) == 1000U + YKV_THINKING_GAP_FRAMES);
    CHECK(ykv_thinking_edge_gain_q16(0U, 1000U, 100U) == 0U);
    CHECK(ykv_thinking_edge_gain_q16(50U, 1000U, 100U) == (1U << 15));
    CHECK(ykv_thinking_edge_gain_q16(99U, 1000U, 100U) ==
          (uint32_t)((99ULL << 16) / 100U));
    CHECK(ykv_thinking_edge_gain_q16(100U, 1000U, 100U) == (1U << 16));
    CHECK(ykv_thinking_edge_gain_q16(500U, 1000U, 100U) == (1U << 16));
    CHECK(ykv_thinking_edge_gain_q16(900U, 1000U, 100U) ==
          (uint32_t)((99ULL << 16) / 100U));
    CHECK(ykv_thinking_edge_gain_q16(999U, 1000U, 100U) == 0U);
    CHECK(ykv_thinking_edge_gain_q16(1000U, 1000U, 100U) == 0U);
    CHECK(ykv_thinking_edge_gain_q16(0U, 1000U, 0U) == (1U << 16));

    /* A beat over the prompt start emits the prompt at the 40% master
     * volume; a beat inside the gap is all zero; a beat straddling the gap
     * end wraps to the prompt start. A beat straddling the prompt end tapers
     * to zero before the gap. */
    CHECK(YKV_THINKING_VOLUME_Q16 == (uint32_t)((40ULL << 16) / 100ULL));
    int16_t prompt[200];
    for (size_t i = 0U; i < 200U; ++i) prompt[i] = 1000;
    const int16_t beat_level = (int16_t)(
        ((1000 * (int32_t)YKV_THINKING_VOLUME_Q16) + 32768) >> 16);
    CHECK(beat_level == 400);
    uint8_t beat[YKV_THINKING_BLOCK_OUTPUT_BYTES];
    CHECK(ykv_thinking_render_beat(prompt, 200U, 0U, 0U, 1U << 16, beat,
                                   sizeof(beat)) == sizeof(beat));
    bool beat_ok = true;
    for (size_t i = 0U; i < 48U; ++i) {
        if (beat[i * 8U + 2U] != (uint8_t)beat_level ||
            beat[i * 8U + 3U] != (uint8_t)(beat_level >> 8)) {
            beat_ok = false;
        }
    }
    CHECK(beat_ok);
    CHECK(ykv_thinking_render_beat(prompt, 200U, 200U + 40U, 0U, 1U << 16,
                                   beat, sizeof(beat)) == sizeof(beat));
    bool gap_ok = true;
    for (size_t i = 0U; i < sizeof(beat); ++i) {
        if (beat[i] != 0U) gap_ok = false;
    }
    CHECK(gap_ok);
    const size_t cycle = ykv_thinking_cycle_frames(200U);
    CHECK(ykv_thinking_render_beat(prompt, 200U, cycle - 40U, 0U, 1U << 16,
                                   beat, sizeof(beat)) == sizeof(beat));
    CHECK(beat[40U * 48U + 2U] == (uint8_t)beat_level &&
          beat[40U * 48U + 3U] == (uint8_t)(beat_level >> 8));
    CHECK(beat[39U * 48U + 2U] == 0U);
    /* The 40% master volume also scales a partial fade gain. */
    CHECK(ykv_thinking_render_beat(prompt, 200U, 0U, 0U, 1U << 15, beat,
                                   sizeof(beat)) == sizeof(beat));
    CHECK((int16_t)((uint16_t)beat[6] | ((uint16_t)beat[7] << 8)) == 200);
    CHECK(ykv_thinking_render_beat(prompt, 200U, 0U, 0U, 1U << 16, beat,
                                   sizeof(beat) - 1U) == 0U);
    CHECK(ykv_thinking_render_beat(prompt, 200U, cycle, 0U, 1U << 16, beat,
                                   sizeof(beat)) == 0U);
    /* The stored heartbeat prompt is the 8 kHz mono heartbeat.wav PCM and is
     * long enough to carry the gap and the edge taper. */
    CHECK(ykv_thinking_pcm_frames == 6909U);
    CHECK(ykv_thinking_pcm_frames > 2U * YKV_THINKING_EDGE_FRAMES);
    CHECK(YKV_THINKING_FADE_OUT_FRAMES % YKV_THINKING_BLOCK_SOURCE_FRAMES == 0U);
    CHECK(YKV_THINKING_GAP_FRAMES % YKV_THINKING_BLOCK_SOURCE_FRAMES == 0U);

    /* Level table: one bucket per peak; percent maps the bucket. */
    uint16_t levels[4] = {0};
    const int16_t pcm[8] = {0, 16384, -32768, 100, 0, 0, 8192, 0};
    ykv_thinking_build_levels(pcm, 8U, levels, 4U);
    CHECK(levels[0] == 16384U && levels[1] == 32767U &&
          levels[2] == 0U && levels[3] == 8192U);
    CHECK(ykv_thinking_level_percent(levels, 4U, 0U, 8U) == 50U);
    /* -32768 is clamped to 32767, so the bucket reports 99%. */
    CHECK(ykv_thinking_level_percent(levels, 4U, 2U, 8U) == 99U);
    CHECK(ykv_thinking_level_percent(levels, 4U, 7U, 8U) == 25U);
}


typedef struct {
    char text[256];
    size_t used;
    size_t calls;
    bool abort_after;
    uint8_t bytes[256];
    size_t byte_used;
    size_t byte_calls;
} sse_capture_t;

static bool sse_text_delta(const char *text, size_t length, void *ctx)
{
    sse_capture_t *capture = (sse_capture_t *)ctx;
    if (capture->used + length >= sizeof(capture->text)) return false;
    memcpy(capture->text + capture->used, text, length);
    capture->used += length;
    capture->text[capture->used] = '\0';
    ++capture->calls;
    if (capture->abort_after) return false;
    return true;
}

static bool sse_bytes_delta(const uint8_t *data, size_t length, void *ctx)
{
    sse_capture_t *capture = (sse_capture_t *)ctx;
    if (capture->byte_used + length > sizeof(capture->bytes)) return false;
    memcpy(capture->bytes + capture->byte_used, data, length);
    capture->byte_used += length;
    ++capture->byte_calls;
    return true;
}

/* STT SSE deltas feed the callback before the stream ends; final hygiene
 * trims invisible whitespace and rejoins split text without duplication. */
static void test_stream_delta_protocols(void)
{
    char text[256] = "";
    size_t used = 0U;
    sse_capture_t capture;
    memset(&capture, 0, sizeof(capture));
    const char *line1 = "data: {\"type\":\"transcript.text.delta\",\"delta\":\"Mer\"}";
    const char *line2 = "data: {\"type\":\"transcript.text.delta\",\"delta\":\"haba\"}";
    const char *line_space = "data: {\"type\":\"transcript.text.delta\",\"delta\":\" \"}";
    CHECK(ykv_json_feed_stt_sse_line(line1, strlen(line1), text, sizeof(text),
                                     &used, sse_text_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(capture.calls == 1U);
    CHECK(strcmp(capture.text, "Mer") == 0);
    CHECK(ykv_json_feed_stt_sse_line(line2, strlen(line2), text, sizeof(text),
                                     &used, sse_text_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(strcmp(capture.text, "Merhaba") == 0);
    CHECK(capture.calls == 2U);
    /* Trailing space makes the raw stream differ from the final trimmed text;
     * hygiene runs at the end instead of rejecting the delta. */
    CHECK(ykv_json_feed_stt_sse_line(line_space, strlen(line_space), text,
                                     sizeof(text), &used, sse_text_delta,
                                     &capture) == YKV_LLM_SSE_EVENT);
    CHECK(strcmp(text, "Merhaba ") == 0);
    CHECK(ykv_json_stt_finish_stream(text, sizeof(text), &used));
    CHECK(strcmp(text, "Merhaba") == 0);
    CHECK(used == strlen("Merhaba"));
    const char *done = "data: {\"type\":\"transcript.text.done\",\"text\":\"Merhaba\"}";
    CHECK(ykv_json_feed_stt_sse_line(done, strlen(done), text, sizeof(text),
                                     &used, sse_text_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(strcmp(text, "Merhaba") == 0);
    const char *sse_done = "data: [DONE]";
    CHECK(ykv_json_feed_stt_sse_line(sse_done, strlen(sse_done), text,
                                     sizeof(text), &used, sse_text_delta,
                                     &capture) == YKV_LLM_SSE_DONE);
    /* A failing callback aborts without corrupting the accumulated text. */
    capture.abort_after = true;
    CHECK(ykv_json_feed_stt_sse_line(line1, strlen(line1), text, sizeof(text),
                                     &used, sse_text_delta, &capture) ==
          YKV_LLM_SSE_ABORT);
    CHECK(strcmp(text, "MerhabaMer") == 0);

    /* LLM content deltas are reported incrementally with the same append. */
    char answer[64] = "";
    size_t answer_used = 0U;
    memset(&capture, 0, sizeof(capture));
    const char *llm1 = "data: {\"choices\":[{\"delta\":{\"content\":\"Yan\"}}]}";
    const char *llm2 = "data: {\"choices\":[{\"delta\":{\"content\":\"it\"}}]}";
    CHECK(ykv_json_feed_llm_sse_delta_line(llm1, strlen(llm1), answer,
                                           sizeof(answer), &answer_used,
                                           sse_text_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(strcmp(capture.text, "Yan") == 0);
    CHECK(ykv_json_feed_llm_sse_delta_line(llm2, strlen(llm2), answer,
                                           sizeof(answer), &answer_used,
                                           sse_text_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(strcmp(capture.text, "Yanit") == 0);
    CHECK(strcmp(answer, "Yanit") == 0);
    CHECK(capture.calls == 2U);

    /* TTS SSE base64 decoded in arbitrary chunk splits, including splits inside
     * a base64 quantum and inside the field name/JSON prefix. */
    const char audio[] =
        "event: speech.audio.delta\n"
        "data: {\"type\":\"speech.audio.delta\",\"audio\":\"EPAg4DDQQMA=\",\"x\":1}\n\n"
        "event: speech.audio.done\n"
        "data: {\"type\":\"speech.audio.done\"}\n\n";
    const uint8_t expected_pcm[8] = {0x10U, 0xf0U, 0x20U, 0xe0U, 0x30U, 0xd0U,
                                     0x40U, 0xc0U};
    for (size_t split = 1U; split < 16U; ++split) {
        ykv_json_tts_sse_t parser;
        ykv_json_tts_sse_init(&parser);
        memset(&capture, 0, sizeof(capture));
        ykv_llm_sse_line_status_t status = YKV_LLM_SSE_EVENT;
        for (size_t pos = 0U; pos < sizeof(audio) - 1U && status == YKV_LLM_SSE_EVENT;
             pos += split) {
            size_t take = sizeof(audio) - 1U - pos;
            if (take > split) take = split;
            status = ykv_json_tts_sse_feed(&parser, audio + pos, take,
                                           sse_bytes_delta, &capture);
        }
        CHECK(status == YKV_LLM_SSE_EVENT || status == YKV_LLM_SSE_DONE);
        if (status == YKV_LLM_SSE_EVENT) {
            status = ykv_json_tts_sse_feed(&parser, "", 0U, sse_bytes_delta,
                                           &capture);
        }
        CHECK(status == YKV_LLM_SSE_DONE);
        CHECK(capture.byte_used == sizeof(expected_pcm));
        CHECK(memcmp(capture.bytes, expected_pcm, sizeof(expected_pcm)) == 0);
        CHECK(ykv_json_tts_sse_feed(&parser, "x", 1U, sse_bytes_delta,
                                    &capture) == YKV_LLM_SSE_DONE);
    }
    /* Non-audio SSE lines (event:) are ignored; bad JSON fails. */
    ykv_json_tts_sse_t parser;
    ykv_json_tts_sse_init(&parser);
    memset(&capture, 0, sizeof(capture));
    CHECK(ykv_json_tts_sse_feed(&parser, "event: speech.audio.delta\n",
                                strlen("event: speech.audio.delta\n"),
                                sse_bytes_delta, &capture) ==
          YKV_LLM_SSE_EVENT);
    CHECK(ykv_json_tts_sse_feed(&parser, "data: not-json\n",
                                strlen("data: not-json\n"),
                                sse_bytes_delta, &capture) ==
          YKV_LLM_SSE_INVALID);
}

int main(void)
{
    test_wake_tone_render();
    test_thinking_loop_render();
    test_wav_round_trip();
    test_wav_rejection();
    test_wav_general_rate();
    test_wav_stream_chunked();
    test_wav_stream_unknown_size();
    test_wav_stream_playback_gain();
    test_json();
    test_stream_request_writer();
    test_tts_and_multipart();
    test_stream_delta_protocols();
    if (s_failures != 0) {
        (void)fprintf(stderr, "%d host product-protocol assertions failed\n", s_failures);
        return 1;
    }
    (void)puts("product protocol: PASS (software only; no provider/audio acceptance)");
    return 0;
}

#include "json_protocol.h"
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

static void test_wav_rejection(void)
{
    uint8_t wav[48];
    ykv_wav_write_header(wav, 4U);
    wav[44] = 1; wav[45] = 0; wav[46] = 2; wav[47] = 0;
    ykv_wav_info_t info;
    CHECK(ykv_wav_parse(wav, sizeof(wav), &info));
    wav[24] = 44; wav[25] = 172;
    CHECK(!ykv_wav_parse(wav, sizeof(wav), &info));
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
    const char llm[] = "{\"model\":\"model\",\"messages\":[{\"role\":\"user\",\"content\":\"Merhaba d\u00fcnya\"}],\"stream\":false}";
    const size_t n = ykv_json_write_llm_request("model", "Merhaba d\u00fcnya", NULL, 0U,
                                                output, sizeof(output));
    CHECK(n == strlen(llm));
    CHECK(n != 0U && memcmp(output, llm, n + 1U) == 0);
    CHECK(ykv_json_write_llm_request("model", "Merhaba", NULL, 0U, output, 8U) == 0U);
    CHECK(ykv_json_write_llm_request("model", "", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", "!!!", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", "\xc0\x80", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", "\xed\xa0\x80", NULL, 0U, output, sizeof(output)) == 0U);
    CHECK(ykv_json_write_llm_request("model", "\xe2\x82", NULL, 0U, output, sizeof(output)) == 0U);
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
        "model", "Merhaba", extras, 3U, output, sizeof(output));
    CHECK(extra_n != 0U);
    CHECK(strstr(output, "\"user\":\"yankivo/esp32/main\"") != NULL);
    CHECK(strstr(output, "\"max_completion_tokens\":900") != NULL);
    CHECK(strstr(output, "\"stream_options\":{\"include_usage\":false}") != NULL);
    CHECK(strstr(output, "\"stream\":false") != NULL);
    CHECK(ykv_json_write_llm_request("model", "Merhaba", NULL, 1U, output,
                                     sizeof(output)) == 0U);
    const char good[] = "{\"text\":\"Ses kayd\u0131\"}";
    CHECK(ykv_json_extract_stt_text(good, sizeof(good) - 1U, output, sizeof(output)));
    CHECK(strcmp(output, "Ses kayd\u0131") == 0);
    const char trailing[] = "{\"text\":\"a\"}x";
    CHECK(!ykv_json_extract_stt_text(trailing, sizeof(trailing) - 1U, output, sizeof(output)));
    const char answer[] = "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Yan\u0131t\"},\"finish_reason\":\"stop\"}]}";
    CHECK(ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, sizeof(output), 100U));
    CHECK(strcmp(output, "Yan\u0131t") == 0);
    const char empty[] = "{\"choices\":[{\"message\":{\"content\":\"\"}}]}";
    CHECK(!ykv_json_extract_llm_answer(empty, sizeof(empty) - 1U, output, sizeof(output), 100U));
    const char tool[] = "{\"choices\":[{\"message\":{\"content\":\"Yan\u0131t\",\"tool_calls\":[]}}]}";
    CHECK(!ykv_json_extract_llm_answer(tool, sizeof(tool) - 1U, output, sizeof(output), 100U));
    const char multiple[] = "{\"choices\":[{\"message\":{\"content\":\"a\"}},{\"message\":{\"content\":\"b\"}}]}";
    CHECK(!ykv_json_extract_llm_answer(multiple, sizeof(multiple) - 1U, output, sizeof(output), 100U));
    CHECK(ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, sizeof(output), 5U));
    CHECK(!ykv_json_extract_llm_answer(answer, sizeof(answer) - 1U, output, sizeof(output), 1U));

    /* Providers may stream SSE even with stream:false; auto handles both. */
    CHECK(ykv_json_extract_llm_answer_auto(answer, sizeof(answer) - 1U, output,
                                           sizeof(output), 100U));
    CHECK(strcmp(output, "Yan\u0131t") == 0);
    const char sse[] =
        "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"Mer\"}}]}\r\n\r\n"
        "data:{\"choices\":[{\"delta\":{\"content\":\"haba\"},\"finish_reason\":\"stop\"}]}\n\n"
        "data: [DONE]\n\n";
    CHECK(ykv_json_extract_llm_answer_auto(sse, sizeof(sse) - 1U, output,
                                           sizeof(output), 100U));
    CHECK(strcmp(output, "Merhaba") == 0);
    CHECK(ykv_json_extract_llm_sse_answer(sse, sizeof(sse) - 1U, output,
                                          sizeof(output), 100U));
    CHECK(strcmp(output, "Merhaba") == 0);
    CHECK(!ykv_json_extract_llm_sse_answer(sse, sizeof(sse) - 1U, output,
                                           sizeof(output), 2U));
    const char sse_truncated[] = "data: {\"choices\":[{\"delta\":{\"content\":\"abcd\"}}]}";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_truncated, sizeof(sse_truncated) - 1U,
                                           output, 4U, 100U));
    const char sse_tool[] =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0}]}}]}\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_tool, sizeof(sse_tool) - 1U,
                                           output, sizeof(output), 100U));
    const char sse_bad[] = "data: not-json\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_bad, sizeof(sse_bad) - 1U,
                                           output, sizeof(output), 100U));
    const char sse_empty[] = "data: [DONE]\n\n";
    CHECK(!ykv_json_extract_llm_sse_answer(sse_empty, sizeof(sse_empty) - 1U,
                                           output, sizeof(output), 100U));
}

static void test_tts_and_multipart(void)
{
    char text[4096];
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100, 1000U,
                                     NULL, 0U, text, sizeof(text)) > 0U);
    CHECK(strstr(text, "\"response_format\":\"wav\"") != NULL);
    CHECK(strstr(text, "\"speed\":1") != NULL);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 49, 1000U,
                                     NULL, 0U, text, sizeof(text)) == 0U);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 201, 1000U,
                                     NULL, 0U, text, sizeof(text)) == 0U);
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100, 1U,
                                     NULL, 0U, text, sizeof(text)) == 0U);
    const ykv_llm_test_extra_t tts_extras[] = {
        {.name = "instructions", .value = "F\u0131s\u0131lda", .type = YKV_LLM_TEST_EXTRA_STRING},
        {.name = "seed", .value = "7", .type = YKV_LLM_TEST_EXTRA_NUMBER},
    };
    CHECK(ykv_json_write_tts_request("tts", "voice", "Merhaba", 100, 1000U,
                                     tts_extras, 2U, text, sizeof(text)) > 0U);
    CHECK(strstr(text, "\"instructions\":\"F\u0131s\u0131lda\"") != NULL);
    CHECK(strstr(text, "\"seed\":7") != NULL);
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

int main(void)
{
    test_wav_round_trip();
    test_wav_rejection();
    test_wav_stream_chunked();
    test_json();
    test_tts_and_multipart();
    if (s_failures != 0) {
        (void)fprintf(stderr, "%d host product-protocol assertions failed\n", s_failures);
        return 1;
    }
    (void)puts("product protocol: PASS (software only; no provider/audio acceptance)");
    return 0;
}

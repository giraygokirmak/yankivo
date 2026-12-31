/* Host transport mock for the STT test-panel request. No network, TLS or
 * provider is contacted: every esp_http_client_* symbol is implemented here
 * so the production ykv_stt_test_transcribe() path can be inspected. This is
 * a HOST-UNIT development test, never SERIAL-HIL or REAL-UPSTREAM evidence. */
#include "unity.h"
#include "llm_client.h"
#include "llm_test_config.h"
#include "json_protocol.h"
#include "wav.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOCK_URL_MAX 256U
#define MOCK_HEADERS_MAX 12U
#define MOCK_VALUE_MAX 160U
#define MOCK_BODY_MAX 32768U

typedef struct {
    char name[48];
    char value[MOCK_VALUE_MAX];
} mock_header_t;

struct esp_http_client {
    char url[MOCK_URL_MAX];
    mock_header_t headers[MOCK_HEADERS_MAX];
    size_t header_count;
    int open_length;
    size_t written;
    int write_calls;
    int max_write;
    uint8_t body[MOCK_BODY_MAX];
    size_t body_written;
    int status;
    const char *response;
    size_t response_length;
    size_t response_position;
    bool opened;
    bool closed;
    int fail_open;
    int fail_write_after;
    int fail_read_after;
    /* Queue of per-request responses for the TTS piece loop (index advances on
     * every init). A null entry falls back to the fields above. */
    const char *piece_bodies[8];
    size_t piece_lengths[8];
    int piece_status[8];
    int piece_fail_read_after[8];
    int piece_fail_write_after[8];
    size_t piece_count;
    size_t piece_index;
    int current_piece;
};

static struct esp_http_client s_client;

static void reset_client(void)
{
    memset(&s_client, 0, sizeof(s_client));
    s_client.status = 200;
    s_client.fail_open = -1;
    s_client.fail_write_after = -1;
    s_client.fail_read_after = -1;
    s_client.current_piece = -1;
    for (size_t i = 0U; i < 8U; ++i) {
        s_client.piece_fail_write_after[i] = -1;
    }
}

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    /* Request-scoped state only: the test pre-loads the response body and the
     * upstream status before calling the production function. */
    const bool queued = s_client.piece_index < s_client.piece_count;
    const int piece = queued ? (int)s_client.piece_index++ : -1;
    memset(s_client.url, 0, sizeof(s_client.url));
    memset(s_client.headers, 0, sizeof(s_client.headers));
    memset(s_client.body, 0, sizeof(s_client.body));
    s_client.header_count = 0U;
    s_client.open_length = 0;
    s_client.written = 0U;
    s_client.write_calls = 0;
    s_client.max_write = 0;
    s_client.body_written = 0U;
    s_client.response_position = 0U;
    s_client.opened = false;
    s_client.closed = false;
    s_client.fail_read_after = -1;
    s_client.current_piece = piece;
    if (queued) {
        const char *body = s_client.piece_bodies[piece];
        s_client.response = body != NULL ? body : "";
        /* Binary WAV fixtures contain NUL bytes; an explicit length is required. */
        s_client.response_length = body != NULL ? s_client.piece_lengths[piece]
                                                : 0U;
        s_client.status = s_client.piece_status[piece] > 0
                              ? s_client.piece_status[piece] : 200;
        s_client.fail_read_after = s_client.piece_fail_read_after[piece] > 0
                                       ? s_client.piece_fail_read_after[piece] : -1;
        s_client.fail_write_after = s_client.piece_fail_write_after[piece];
    }
    if (config == NULL || config->url == NULL) return NULL;
    const size_t length = strlen(config->url);
    if (length >= sizeof(s_client.url)) return NULL;
    memcpy(s_client.url, config->url, length + 1U);
    return &s_client;
}

esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *key,
                                     const char *value)
{
    if (client == NULL || key == NULL || value == NULL) return ESP_ERR_INVALID_ARG;
    if (client->header_count >= MOCK_HEADERS_MAX) return ESP_ERR_NO_MEM;
    mock_header_t *header = &client->headers[client->header_count];
    (void)snprintf(header->name, sizeof(header->name), "%s", key);
    (void)snprintf(header->value, sizeof(header->value), "%s", value);
    ++client->header_count;
    return ESP_OK;
}

esp_err_t esp_http_client_open(esp_http_client_handle_t client, int write_len)
{
    if (client == NULL) return ESP_ERR_INVALID_ARG;
    if (client->fail_open >= 0) return (esp_err_t)client->fail_open;
    client->open_length = write_len;
    client->opened = true;
    return ESP_OK;
}

int esp_http_client_write(esp_http_client_handle_t client, const char *buffer, int len)
{
    if (client == NULL || buffer == NULL || len < 0) return -1;
    ++client->write_calls;
    if (len > client->max_write) client->max_write = len;
    if (client->fail_write_after >= 0 &&
        client->written >= (size_t)client->fail_write_after) {
        return -1;
    }
    if (client->body_written + (size_t)len <= sizeof(client->body)) {
        memcpy(client->body + client->body_written, buffer, (size_t)len);
        client->body_written += (size_t)len;
    }
    client->written += (size_t)len;
    return len;
}

int esp_http_client_fetch_headers(esp_http_client_handle_t client)
{
    if (client == NULL || !client->opened) return -1;
    return (int)client->response_length;
}

int esp_http_client_get_status_code(esp_http_client_handle_t client)
{
    return client != NULL ? client->status : -1;
}

int64_t esp_http_client_get_content_length(esp_http_client_handle_t client)
{
    return client != NULL ? (int64_t)client->response_length : -1;
}

const char *esp_err_to_name(esp_err_t code)
{
    return code == ESP_OK ? "ESP_OK" : "ESP_FAIL";
}

int esp_http_client_read(esp_http_client_handle_t client, char *buffer, int len)
{
    if (client == NULL || buffer == NULL || len < 0) return -1;
    if (client->fail_read_after >= 0 &&
        client->response_position >= (size_t)client->fail_read_after) {
        return -1;
    }
    const size_t remaining = client->response_length - client->response_position;
    size_t count = remaining < (size_t)len ? remaining : (size_t)len;
    if (client->fail_read_after >= 0 &&
        client->response_position + count > (size_t)client->fail_read_after) {
        count = (size_t)client->fail_read_after - client->response_position;
    }
    if (count != 0U) {
        memcpy(buffer, client->response + client->response_position, count);
        client->response_position += count;
    }
    return (int)count;
}

bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client)
{
    return client != NULL && client->response_position >= client->response_length;
}

esp_err_t esp_http_client_close(esp_http_client_handle_t client)
{
    if (client != NULL) client->closed = true;
    return ESP_OK;
}

esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client)
{
    (void)client;
    return ESP_OK;
}

/* ---- fixtures ---------------------------------------------------------- */

static const uint8_t s_wav[100] = {0};

typedef struct {
    const uint8_t *data;
    size_t length;
    size_t position;
    size_t fail_at;
    size_t chunk;
} wav_reader_t;

static bool read_wav(void *ctx, uint8_t *buffer, size_t capacity, size_t *received)
{
    wav_reader_t *reader = (wav_reader_t *)ctx;
    if (reader == NULL || buffer == NULL || received == NULL) return false;
    if (reader->fail_at != 0U && reader->position >= reader->fail_at) return false;
    size_t count = reader->length - reader->position;
    if (count > capacity) count = capacity;
    if (reader->chunk != 0U && count > reader->chunk) count = reader->chunk;
    memcpy(buffer, reader->data + reader->position, count);
    reader->position += count;
    *received = count;
    return true;
}

static void make_config(ykv_llm_test_config_t *config)
{
    ykv_llm_test_defaults(config);
    (void)snprintf(config->base_url, sizeof(config->base_url),
                   "http://192.168.2.10:5151/v1");
    (void)snprintf(config->model_id, sizeof(config->model_id),
                   "openai/whisper-large-v3");
    (void)snprintf(config->language, sizeof(config->language), "tr");
    config->timeout_s = 120U;
    config->header_count = 1U;
    (void)snprintf(config->headers[0].name, sizeof(config->headers[0].name),
                   "Authorization");
    (void)snprintf(config->headers[0].value, sizeof(config->headers[0].value),
                   "/stt-test-token");
}

static const char *find_header(const char *name)
{
    for (size_t i = 0U; i < s_client.header_count; ++i) {
        if (strcmp(s_client.headers[i].name, name) == 0) return s_client.headers[i].value;
    }
    return NULL;
}

static size_t expected_body_length(size_t wav_length)
{
    char head[1024];
    size_t head_length = 0U;
    for (size_t i = 0U; i < 3U; ++i) {
        head_length += ykv_json_append_stt_part(head + head_length,
                                                sizeof(head) - head_length, i, NULL,
                                                0U, "openai/whisper-large-v3", "tr");
    }
    char tail[128];
    const size_t tail_length = ykv_json_append_stt_part(
        tail, sizeof(tail), YKV_STT_MULTIPART_PARTS - 1U, NULL, 0U,
        "openai/whisper-large-v3", "tr");
    return head_length + wav_length + tail_length;
}

static const uint8_t *find_bytes(const uint8_t *haystack, size_t haystack_length,
                                 const uint8_t *needle, size_t needle_length)
{
    if (needle_length > haystack_length) return NULL;
    for (size_t i = 0U; i + needle_length <= haystack_length; ++i) {
        if (memcmp(haystack + i, needle, needle_length) == 0) return haystack + i;
    }
    return NULL;
}

/* Decode an HTTP/1.1 chunked body. Returns the decoded length, 0 on a framing
 * error; terminated is set when the zero-length final chunk is present. */
static size_t decode_chunked(const uint8_t *body, size_t length,
                             uint8_t *output, size_t capacity, bool *terminated)
{
    size_t input = 0U;
    size_t used = 0U;
    *terminated = false;
    while (input < length) {
        size_t size = 0U;
        bool digits = false;
        for (;;) {
            if (input >= length) return 0U;
            const char c = (char)body[input++];
            if (c == '\r') {
                if (input >= length || body[input] != '\n') return 0U;
                ++input;
                break;
            }
            unsigned digit = 0U;
            if (c >= '0' && c <= '9') digit = (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') digit = (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = (unsigned)(c - 'A' + 10);
            else return 0U;
            size = size * 16U + digit;
            digits = true;
        }
        if (!digits) return 0U;
        if (size == 0U) {
            *terminated = true;
            return used;
        }
        if (size > length - input || size > capacity - used) return 0U;
        memcpy(output + used, body + input, size);
        used += size;
        input += size;
        if (input + 2U > length || body[input] != '\r' ||
            body[input + 1U] != '\n') {
            return 0U;
        }
        input += 2U;
    }
    return 0U;
}

void setUp(void) { reset_client(); }
void tearDown(void) {}

/* The STT request must carry the multipart boundary as Content-Type and JSON as
 * Accept. Passing them in the wrong order silently produced
 * `Content-Type: application/json` with a multipart body upstream. */
static void test_stt_headers_and_streaming_body(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    s_client.response = "{\"text\":\"merhaba\"}";
    s_client.response_length = strlen(s_client.response);
    char text[64];
    int status = 0;

    const esp_err_t result = ykv_stt_test_transcribe(
        &config, true, 1024U * 1024U, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_STRING("merhaba", text);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(sizeof(s_wav), reader.position);
    TEST_ASSERT_TRUE(s_client.opened);
    TEST_ASSERT_TRUE(s_client.closed);
    TEST_ASSERT_EQUAL_STRING("http://192.168.2.10:5151/v1/audio/transcriptions",
                             s_client.url);

    const char *content_type = find_header("Content-Type");
    const char *accept = find_header("Accept");
    TEST_ASSERT_NOT_NULL(content_type);
    TEST_ASSERT_NOT_NULL(accept);
    char expected_type[72];
    (void)snprintf(expected_type, sizeof(expected_type),
                   "multipart/form-data; boundary=%s", ykv_stt_multipart_boundary);
    TEST_ASSERT_EQUAL_STRING(expected_type, content_type);
    TEST_ASSERT_EQUAL_STRING("text/event-stream, application/json", accept);
    TEST_ASSERT_EQUAL_STRING("/stt-test-token", find_header("Authorization"));

    TEST_ASSERT_EQUAL_INT((int)expected_body_length(sizeof(s_wav)), s_client.open_length);
    TEST_ASSERT_EQUAL_UINT((size_t)s_client.open_length, s_client.written);
    TEST_ASSERT_EQUAL_UINT((size_t)s_client.open_length, s_client.body_written);
    const uint8_t *wav_in_body = find_bytes(s_client.body, s_client.body_written,
                                            s_wav, sizeof(s_wav));
    TEST_ASSERT_NOT_NULL(wav_in_body);
    TEST_ASSERT_EQUAL_MEMORY(s_wav, wav_in_body, sizeof(s_wav));
    static const char ending[] = "--\r\n";
    TEST_ASSERT_EQUAL_MEMORY(ending, s_client.body + s_client.body_written - 4U, 4U);
}

static void test_stt_upstream_status_is_reported(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    s_client.response = "{\"error\":\"bad\"}";
    s_client.response_length = strlen(s_client.response);
    s_client.status = 502;
    char text[64] = "previous";
    int status = 0;

    const esp_err_t result = ykv_stt_test_transcribe(
        &config, true, 1024U * 1024U, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(502, status);
    TEST_ASSERT_EQUAL_STRING("", text);
}

static void test_stt_rejects_bad_wav_length(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    char text[64];
    int status = 0;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG,
                          ykv_stt_test_transcribe(&config, true, 1024U * 1024U, 43U, read_wav,
                                                  &reader, text, sizeof(text), &status));
    TEST_ASSERT_EQUAL_UINT(0U, s_client.header_count);
}

static void test_stt_stops_after_audio_read_failure(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 48U, 16U};
    s_client.response = "{\"text\":\"x\"}";
    s_client.response_length = strlen(s_client.response);
    char text[64];
    int status = 0;

    const esp_err_t result = ykv_stt_test_transcribe(
        &config, true, 1024U * 1024U, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_TRUE(s_client.written < (size_t)s_client.open_length);
    TEST_ASSERT_EQUAL_STRING("", text);
}

/* The streamed capture has no final length when the request starts: the body
 * must use chunked transfer encoding and a WAV header with unknown sizes, yet
 * still carry the same multipart fields and closing boundary. */
static void test_stt_stream_chunked_unknown_length(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    s_client.response = "{\"text\":\"stream\"}";
    s_client.response_length = strlen(s_client.response);
    char text[64];
    int status = 0;
    size_t pcm_bytes = 0U;

    const esp_err_t result = ykv_stt_test_transcribe_stream(
        &config, true, 1024U * 1024U, read_wav, &reader, text, sizeof(text), &status,
        &pcm_bytes);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_STRING("stream", text);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(sizeof(s_wav), reader.position);
    TEST_ASSERT_EQUAL_UINT(sizeof(s_wav), pcm_bytes);
    TEST_ASSERT_TRUE(s_client.opened);
    TEST_ASSERT_TRUE(s_client.closed);
    TEST_ASSERT_EQUAL_INT(-1, s_client.open_length);
    TEST_ASSERT_EQUAL_STRING("http://192.168.2.10:5151/v1/audio/transcriptions",
                             s_client.url);
    TEST_ASSERT_EQUAL_STRING("/stt-test-token", find_header("Authorization"));
    char expected_type[72];
    (void)snprintf(expected_type, sizeof(expected_type),
                   "multipart/form-data; boundary=%s", ykv_stt_multipart_boundary);
    TEST_ASSERT_EQUAL_STRING(expected_type, find_header("Content-Type"));

    uint8_t payload[2048];
    bool terminated = false;
    const size_t payload_length = decode_chunked(
        s_client.body, s_client.body_written, payload, sizeof(payload),
        &terminated);
    TEST_ASSERT_TRUE(terminated);
    TEST_ASSERT_TRUE(payload_length > 0U);

    char head[1024];
    size_t head_length = 0U;
    for (size_t i = 0U; i < 3U; ++i) {
        head_length += ykv_json_append_stt_part(
            head + head_length, sizeof(head) - head_length, i, NULL, 0U,
            "openai/whisper-large-v3", "tr");
    }
    uint8_t streaming[YKV_WAV_HEADER_BYTES];
    ykv_wav_write_streaming_header(streaming);
    TEST_ASSERT_EQUAL_MEMORY(streaming, payload + head_length,
                             YKV_WAV_HEADER_BYTES);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, payload[head_length + 4U]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, payload[head_length + 7U]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, payload[head_length + 40U]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, payload[head_length + 43U]);
    TEST_ASSERT_EQUAL_MEMORY(s_wav, payload + head_length + YKV_WAV_HEADER_BYTES,
                             sizeof(s_wav));
    char tail[128];
    const size_t tail_length = ykv_json_append_stt_part(
        tail, sizeof(tail), YKV_STT_MULTIPART_PARTS - 1U, NULL, 0U,
        "openai/whisper-large-v3", "tr");
    TEST_ASSERT_EQUAL_UINT(head_length + YKV_WAV_HEADER_BYTES + sizeof(s_wav) +
                               tail_length,
                           payload_length);
    TEST_ASSERT_EQUAL_MEMORY(tail, payload + payload_length - tail_length,
                             tail_length);
}

static void test_stt_stream_reports_upstream_status(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    s_client.response = "{\"text\":\"\"}";
    s_client.response_length = strlen(s_client.response);
    s_client.status = 502;
    char text[64] = "previous";
    int status = 0;
    size_t pcm_bytes = 0U;

    const esp_err_t result = ykv_stt_test_transcribe_stream(
        &config, true, 1024U * 1024U, read_wav, &reader, text, sizeof(text), &status,
        &pcm_bytes);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(502, status);
    TEST_ASSERT_EQUAL_STRING("", text);
    TEST_ASSERT_EQUAL_UINT(sizeof(s_wav), pcm_bytes);
    bool terminated = false;
    uint8_t payload[2048];
    (void)decode_chunked(s_client.body, s_client.body_written, payload,
                         sizeof(payload), &terminated);
    TEST_ASSERT_TRUE(terminated);
}

/* Extra request-body fields must be serialized on the wire with their JSON
 * type, not folded into the text or dropped. */
static void test_llm_extra_fields_in_body(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    config.extra_count = 2U;
    (void)snprintf(config.extras[0].name, sizeof(config.extras[0].name), "user");
    (void)snprintf(config.extras[0].value, sizeof(config.extras[0].value),
                   "yankivo/esp32/main");
    config.extras[0].type = YKV_LLM_TEST_EXTRA_STRING;
    (void)snprintf(config.extras[1].name, sizeof(config.extras[1].name),
                   "max_completion_tokens");
    (void)snprintf(config.extras[1].value, sizeof(config.extras[1].value), "900");
    config.extras[1].type = YKV_LLM_TEST_EXTRA_NUMBER;
    s_client.response = "{\"choices\":[{\"message\":{\"content\":\"ok\"}}]}";
    s_client.response_length = strlen(s_client.response);
    char answer[32] = "";
    int status = 0;

    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_test_chat(&config, true, "Merhaba", answer, sizeof(answer), &status));
    TEST_ASSERT_EQUAL_STRING("ok", answer);
    TEST_ASSERT_TRUE(s_client.opened);
    TEST_ASSERT_EQUAL_INT((int)s_client.body_written, s_client.open_length);
    const char *body = (const char *)s_client.body;
    TEST_ASSERT_NOT_NULL(strstr(body, "\"user\":\"yankivo/esp32/main\""));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"max_completion_tokens\":900"));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"stream\":true"));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"content\":\"Merhaba\""));
    TEST_ASSERT_NULL(strstr(body, "\"role\":\"system\""));

    /* A saved system prompt is sent first; the user message stays the input. */
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(
        &config, "T\u00fcrk\u00e7e ve k\u0131sa yan\u0131t ver."));
    s_client.response = "{\"choices\":[{\"message\":{\"content\":\"ok\"}}]}";
    s_client.response_length = strlen(s_client.response);
    s_client.body_written = 0U;
    answer[0] = '\0';
    status = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_test_chat(&config, true, "Merhaba", answer, sizeof(answer), &status));
    TEST_ASSERT_EQUAL_STRING("ok", answer);
    const char *system_body = (const char *)s_client.body;
    TEST_ASSERT_NOT_NULL(strstr(system_body,
        "\"messages\":[{\"role\":\"system\",\"content\":\"T\u00fcrk\u00e7e ve k\u0131sa yan\u0131t ver.\"},"
        "{\"role\":\"user\",\"content\":\"Merhaba\"}]"));
    TEST_ASSERT_NOT_NULL(strstr(system_body, "\"user\":\"yankivo/esp32/main\""));

    /* An 18,606-character system prompt and a long user prompt must both
     * round-trip into the complete mocked request body. */
    const size_t long_system_length = 18606U;
    const size_t long_user_length = 2048U;
    char *long_system = (char *)malloc(long_system_length + 1U);
    char *long_user = (char *)malloc(long_user_length + 1U);
    TEST_ASSERT_NOT_NULL(long_system);
    TEST_ASSERT_NOT_NULL(long_user);
    memset(long_system, 'S', long_system_length);
    long_system[long_system_length] = '\0';
    memset(long_user, 'u', long_user_length);
    long_user[long_user_length] = '\0';
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, long_system));
    static char big_body[MOCK_BODY_MAX];
    s_client.response = "{\"choices\":[{\"message\":{\"content\":\"ok\"}}]}";
    s_client.response_length = strlen(s_client.response);
    s_client.body_written = 0U;
    answer[0] = '\0';
    status = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_test_chat(&config, true, long_user, answer, sizeof(answer), &status));
    TEST_ASSERT_EQUAL_STRING("ok", answer);
    TEST_ASSERT_EQUAL_UINT(s_client.written, (size_t)s_client.open_length);
    TEST_ASSERT_EQUAL_UINT(s_client.written, s_client.body_written);
    TEST_ASSERT_TRUE((size_t)s_client.body_written < sizeof(big_body));
    memcpy(big_body, s_client.body, (size_t)s_client.body_written);
    big_body[s_client.body_written] = '\0';
    TEST_ASSERT_NOT_NULL(strstr(big_body, "\"role\":\"system\""));
    TEST_ASSERT_NOT_NULL(strstr(big_body, long_system));
    TEST_ASSERT_NOT_NULL(strstr(big_body, long_user));
    TEST_ASSERT_TRUE(strlen(big_body) > long_system_length + long_user_length);
    free(long_system);
    free(long_user);
    ykv_llm_test_wipe(&config);
}

/* STT extra fields are multipart text parts placed before the file part. */
static void test_stt_extra_form_field_in_body(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    config.extra_count = 1U;
    (void)snprintf(config.extras[0].name, sizeof(config.extras[0].name), "prompt");
    (void)snprintf(config.extras[0].value, sizeof(config.extras[0].value),
                   "yankivo testi");
    config.extras[0].type = YKV_LLM_TEST_EXTRA_STRING;
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    s_client.response = "{\"text\":\"merhaba\"}";
    s_client.response_length = strlen(s_client.response);
    char text[64];
    int status = 0;

    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_stt_test_transcribe(&config, true, 1024U * 1024U, sizeof(s_wav), read_wav, &reader,
                                text, sizeof(text), &status));
    TEST_ASSERT_EQUAL_STRING("merhaba", text);
    TEST_ASSERT_EQUAL_INT((int)s_client.body_written, s_client.open_length);
    static const char needle[] = "name=\"prompt\"\r\n\r\nyankivo testi";
    const uint8_t *extra = find_bytes(s_client.body, s_client.body_written,
                                      (const uint8_t *)needle, sizeof(needle) - 1U);
    const uint8_t *file = find_bytes(s_client.body, s_client.body_written,
                                     (const uint8_t *)"name=\"file\"", 11U);
    TEST_ASSERT_NOT_NULL(extra);
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_TRUE(file > extra);
}

/* ---- TTS test-panel streaming ------------------------------------------ */

#define TTS_FIXTURE_PCM 8U

/* One provider answer: 44-byte WAV header declaring TTS_FIXTURE_PCM bytes. */
static size_t make_tts_wav(uint8_t *out, size_t capacity, uint8_t value)
{
    TEST_ASSERT_TRUE(capacity >= 44U + TTS_FIXTURE_PCM);
    memcpy(out, "RIFF", 4U);
    const uint32_t riff = (uint32_t)(36U + TTS_FIXTURE_PCM);
    memcpy(out + 4U, &riff, 4U);
    memcpy(out + 8U, "WAVEfmt ", 8U);
    const uint32_t fmt_size = 16U;
    memcpy(out + 16U, &fmt_size, 4U);
    const uint16_t pcm = 1U;
    const uint16_t channels = 1U;
    const uint32_t rate = 48000U;
    const uint32_t byte_rate = 96000U;
    const uint16_t align = 2U;
    const uint16_t bits = 16U;
    memcpy(out + 20U, &pcm, 2U);
    memcpy(out + 22U, &channels, 2U);
    memcpy(out + 24U, &rate, 4U);
    memcpy(out + 28U, &byte_rate, 4U);
    memcpy(out + 32U, &align, 2U);
    memcpy(out + 34U, &bits, 2U);
    memcpy(out + 36U, "data", 4U);
    const uint32_t data_size = TTS_FIXTURE_PCM;
    memcpy(out + 40U, &data_size, 4U);
    memset(out + 44U, value, TTS_FIXTURE_PCM);
    return 44U + TTS_FIXTURE_PCM;
}

typedef struct {
    size_t starts;
    size_t bytes;
    uint8_t first[64];
    size_t first_length;
    bool fail_write;
} tts_sink_t;

static esp_err_t sink_start(void *opaque)
{
    tts_sink_t *sink = (tts_sink_t *)opaque;
    if (sink == NULL) return ESP_ERR_INVALID_ARG;
    ++sink->starts;
    return ESP_OK;
}

static esp_err_t sink_write(void *opaque, const uint8_t *data, size_t length)
{
    tts_sink_t *sink = (tts_sink_t *)opaque;
    if (sink == NULL) return ESP_ERR_INVALID_ARG;
    if (sink->fail_write) return ESP_FAIL;
    /* Keep the leading bytes of the stream across multiple writes (header and
     * first PCM chunk) for assertions. */
    if (sink->first_length < sizeof(sink->first)) {
        size_t take = sizeof(sink->first) - sink->first_length;
        if (take > length) take = length;
        memcpy(sink->first + sink->first_length, data, take);
        sink->first_length += take;
    }
    sink->bytes += length;
    return ESP_OK;
}

static void make_tts_config(ykv_llm_test_config_t *config)
{
    make_config(config);
    (void)snprintf(config->model_id, sizeof(config->model_id), "openbmb/VoxCPM2");
    (void)snprintf(config->voice_id, sizeof(config->voice_id), "default");
}

/* The response stream must start exactly once, after the first PCM chunk, and
 * each provider answer's PCM must be appended behind the single 44-byte header.
 * A short sentence yields one provider call and 44 + PCM bytes on the wire. */
static void test_tts_stream_single_piece(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    const size_t wav_length = make_tts_wav(wav, sizeof(wav), 0x21U);
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + TTS_FIXTURE_PCM, sink.bytes);
    TEST_ASSERT_NOT_NULL(strstr((const char *)s_client.body,
                                "\"input\":\"Merhaba Giray.\""));
    TEST_ASSERT_EQUAL_STRING("http://192.168.2.10:5151/v1/audio/speech",
                             s_client.url);
    TEST_ASSERT_EQUAL_STRING("/stt-test-token", find_header("Authorization"));
    /* The streamed header uses the unknown-length marker (sizes patched by
     * the browser once the blob is complete). */
    TEST_ASSERT_EQUAL_UINT8(0xFFU, sink.first[4]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, sink.first[40]);
    TEST_ASSERT_EQUAL_UINT8(0x21U, sink.first[44]);
}

/* OpenAI stream:true + response_format:"pcm" returns raw PCM16 LE mono at
 * 24 kHz with no RIFF header. The firmware must wrap it in the synthetic
 * streaming WAV header, start immediately, and forward every PCM byte. */
static void test_tts_stream_openai_pcm(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static const uint8_t pcm[8] = {
        0x10U, 0xf0U, 0x20U, 0xe0U, 0x30U, 0xd0U, 0x40U, 0xc0U,
    };
    /* The request asks for stream_format:"sse"; base64 of the 8 PCM bytes. */
    static const char sse[] =
        "event: speech.audio.delta\r\n"
        "data: {\"type\":\"speech.audio.delta\",\"audio\":\"EPAg4DDQQMA=\"}\r\n\r\n"
        "event: speech.audio.done\r\n"
        "data: {\"type\":\"speech.audio.done\"}\r\n\r\n";
    s_client.response = sse;
    s_client.response_length = strlen(sse);
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + sizeof(pcm), sink.bytes);
    TEST_ASSERT_NOT_NULL(strstr((const char *)s_client.body,
                                "\"response_format\":\"pcm\",\"stream\":true,"
                                "\"sample_rate\":24000"));
    TEST_ASSERT_NOT_NULL(strstr((const char *)s_client.body,
                                "\"stream_format\":\"sse\""));
    TEST_ASSERT_EQUAL_STRING("text/event-stream, audio/pcm, audio/wav", find_header("Accept"));
    TEST_ASSERT_EQUAL_UINT8('R', sink.first[0]);
    TEST_ASSERT_EQUAL_UINT8('I', sink.first[1]);
    TEST_ASSERT_EQUAL_UINT8('F', sink.first[2]);
    TEST_ASSERT_EQUAL_UINT8('F', sink.first[3]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, sink.first[4]);
    TEST_ASSERT_EQUAL_UINT8(0xFFU, sink.first[40]);
    TEST_ASSERT_EQUAL_UINT8(1U, sink.first[20]);
    TEST_ASSERT_EQUAL_UINT8(0U, sink.first[21]);
    TEST_ASSERT_EQUAL_UINT8(1U, sink.first[22]);
    TEST_ASSERT_EQUAL_UINT8(0U, sink.first[23]);
    TEST_ASSERT_EQUAL_UINT8(0xc0U, sink.first[24]);
    TEST_ASSERT_EQUAL_UINT8(0x5dU, sink.first[25]);
    TEST_ASSERT_EQUAL_UINT8(0x00U, sink.first[26]);
    TEST_ASSERT_EQUAL_UINT8(0x00U, sink.first[27]);
    TEST_ASSERT_EQUAL_UINT8(0x80U, sink.first[28]);
    TEST_ASSERT_EQUAL_UINT8(0xbbU, sink.first[29]);
    TEST_ASSERT_EQUAL_UINT8(2U, sink.first[32]);
    TEST_ASSERT_EQUAL_UINT8(16U, sink.first[34]);
    TEST_ASSERT_EQUAL_MEMORY(pcm, sink.first + 44U, sizeof(pcm));
    ykv_llm_test_wipe(&config);
}

/* A mid-stream provider read failure after PCM bytes arrived must keep the
 * already-forwarded audio and report failure to the caller (portal ends the
 * chunked body cleanly; the decoder finishes the unknown-length WAV). */
static void test_tts_stream_pcm_midstream_failure(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t pcm[16];
    for (size_t i = 0U; i < sizeof(pcm); ++i) pcm[i] = (uint8_t)(0x40U + i);
    s_client.piece_count = 1U;
    s_client.piece_bodies[0] = (const char *)pcm;
    s_client.piece_lengths[0] = sizeof(pcm);
    s_client.piece_status[0] = 200;
    s_client.piece_fail_read_after[0] = 8;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + 8U, sink.bytes);
    TEST_ASSERT_EQUAL_MEMORY(pcm, sink.first + 44U, 8U);
    ykv_llm_test_wipe(&config);
}

/* A WAV-looking body that is not a valid RIFF/WAVE stream is rejected as an
 * invalid response, never reinterpreted as raw PCM. */
static void test_tts_stream_invalid_riff_is_rejected(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static const char bad_wav[] = "RIFF1234notA";
    s_client.piece_count = 2U;
    s_client.piece_bodies[0] = bad_wav;
    s_client.piece_lengths[0] = sizeof(bad_wav) - 1U;
    s_client.piece_status[0] = 200;
    s_client.piece_bodies[1] = bad_wav;
    s_client.piece_lengths[1] = sizeof(bad_wav) - 1U;
    s_client.piece_status[1] = 200;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(0U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(0U, sink.bytes);
    ykv_llm_test_wipe(&config);
}

/* Provider input is sent without speech-model text rewriting: Markdown, a
 * parenthesized prefix, braces, an emoji, currency and digits reach the TTS
 * request as written instead of being converted to spoken Turkish. */
static void test_tts_stream_raw_input_is_not_rewritten(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    const size_t wav_length = make_tts_wav(wav, sizeof(wav), 0x29U);
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;
    const char *input =
        "(gen\u00e7 kad\u0131n) **Kal\u0131n** 917 {x} \xf0\x9f\x8e\x89 \xe2\x82\xba";

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, input, &status, sink_start, sink_write, &sink);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_NOT_NULL(strstr(
        (const char *)s_client.body,
        "\"input\":\"(gen\u00e7 kad\u0131n) **Kal\u0131n** 917 {x} "
        "\xf0\x9f\x8e\x89 \xe2\x82\xba\""));
    ykv_llm_test_wipe(&config);
}

/* A read failure after some PCM was already sent must keep the started
 * stream: the function reports the failure to its caller, which ends the
 * chunked response cleanly (portal) and the already-delivered PCM stays
 * intact and playable (never a bare transport failure). */
static void test_tts_stream_keeps_started_stream_on_midstream_failure(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    (void)make_tts_wav(wav, sizeof(wav), 0x33U);
    s_client.piece_count = 1U;
    s_client.piece_bodies[0] = (const char *)wav;
    s_client.piece_lengths[0] = sizeof(wav);
    s_client.piece_status[0] = 200;
    /* Header (44 bytes) succeeds, then the first PCM read returns 4 bytes and
     * the next read fails mid-body. */
    s_client.piece_fail_read_after[0] = 48;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;
    char input[512];
    (void)snprintf(input, sizeof(input), "%s %s",
                   "Birinci cumle burada uzun uzun anlatilir ve acikca bitirilir.",
                   "Ikinci cumle ayni tek saglayici isteginde gonderilir ve "
                   "metnin tamami tek parca olarak akar.");

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, input, &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + 4U, sink.bytes);
    TEST_ASSERT_EQUAL_UINT8(0x33U, sink.first[44]);
    TEST_ASSERT_EQUAL_INT(200, status);
}

/* The whole answer must go to the provider in ONE request: sentence pieces
 * caused per-boundary provider waits and audible playback gaps. */
static void test_tts_stream_sends_whole_answer_in_one_request(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    const size_t wav_length = make_tts_wav(wav, sizeof(wav), 0x37U);
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;
    const char *input =
        "Birinci cumle burada uzun uzun anlatilir ve acikca bitirilir. "
        "Ikinci cumle de ayni istekte gonderilir; metin parcalara bolunmez "
        "ve saglayici tum konusmayi tek bir akis olarak uretir. "
        "Ucuncu cumle ozellikle uzun bir kuyrukla devam eder ve parca "
        "siniri olusturmamasi gerektigini dogrular.";

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, input, &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + TTS_FIXTURE_PCM, sink.bytes);
    TEST_ASSERT_EQUAL_UINT(0U, s_client.piece_index);
    TEST_ASSERT_NOT_NULL(strstr((const char *)s_client.body,
                                "\"input\":\"Birinci cumle burada uzun uzun "
                                "anlatilir ve acikca bitirilir. Ikinci cumle"));
    TEST_ASSERT_NOT_NULL(strstr((const char *)s_client.body,
                                "siniri olusturmamasi gerektigini dogrular.\""));
}

/* A failure of the first piece (before any byte reached the client) is a
 * normal JSON error path: start() is not called and the failure is returned. */
static void test_tts_stream_first_piece_failure_is_reported(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    s_client.piece_count = 2U; /* both attempts fail with HTTP 500 */
    s_client.piece_bodies[0] = "";
    s_client.piece_bodies[1] = "";
    s_client.piece_status[0] = 500;
    s_client.piece_status[1] = 500;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(0U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(0U, sink.bytes);
    TEST_ASSERT_EQUAL_INT(500, status);
}

/* A transient failure of a piece is retried once before it counts. The first
 * attempt returns HTTP 500, the retry succeeds: audio must arrive complete. */
static void test_tts_stream_retries_piece_once(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    (void)make_tts_wav(wav, sizeof(wav), 0x45U);
    s_client.piece_count = 2U;
    s_client.piece_bodies[0] = "";
    s_client.piece_status[0] = 502;
    s_client.piece_bodies[1] = (const char *)wav;
    s_client.piece_lengths[1] = sizeof(wav);
    s_client.piece_status[1] = 200;
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;

    const esp_err_t result = ykv_tts_test_stream(
        &config, true, "Merhaba Giray.", &status,
        sink_start, sink_write, &sink);

    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + TTS_FIXTURE_PCM, sink.bytes);
    TEST_ASSERT_EQUAL_UINT8(0x45U, sink.first[44]);
}

/* Streamed LLM request bodies must match the allocation-free writer exactly and
 * be written in bounded pieces; SSE answers with blank/comment lines and long
 * lines spanning several socket reads must still concatenate correctly. */
static void test_llm_streamed_request_and_sse_answer(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    config.extra_count = 1U;
    (void)snprintf(config.extras[0].name, sizeof(config.extras[0].name), "user");
    (void)snprintf(config.extras[0].value, sizeof(config.extras[0].value),
                   "yankivo/esp32/main");
    config.extras[0].type = YKV_LLM_TEST_EXTRA_STRING;
    char prompt[700];
    memset(prompt, 'p', sizeof(prompt) - 1U);
    prompt[sizeof(prompt) - 1U] = '\0';
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, prompt));
    const char *input = "Merhaba \"d\u00fcnya\"";
    const size_t request_size = ykv_json_llm_request_size(
        config.model_id, prompt, input, config.extras, config.extra_count);
    TEST_ASSERT_TRUE(request_size > 700U);
    char *expected = (char *)malloc(request_size);
    TEST_ASSERT_NOT_NULL(expected);
    const size_t expected_length = ykv_json_write_llm_request(
        config.model_id, prompt, input, config.extras, config.extra_count,
        expected, request_size);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(request_size - 1U),
                             (uint32_t)expected_length);

    /* SSE with leading empty line, comment/keepalive, CRLF, a long content
     * event that crosses both the 512-byte read and the 1 KiB staging buffer,
     * and a second event after blank separators. */
    char long_content[900];
    memset(long_content, 'A', sizeof(long_content) - 1U);
    long_content[sizeof(long_content) - 1U] = '\0';
    char sse[4096];
    const int sse_length = snprintf(
        sse, sizeof(sse),
        "\n\n: keepalive\r\n\r\n"
        "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\r\n\r\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"%s\"}}]}\n\n"
        "\r\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\" son\"}}]}\n\n"
        "data: [DONE]\n\n",
        long_content);
    TEST_ASSERT_TRUE(sse_length > 0 && (size_t)sse_length < sizeof(sse));
    static char expected_answer[1100];
    (void)snprintf(expected_answer, sizeof(expected_answer), "%s son",
                   long_content);
    s_client.response = sse;
    s_client.response_length = (size_t)sse_length;
    char answer[1100] = "";
    int status = 0;
    const esp_err_t result = ykv_llm_test_chat(
        &config, true, input, answer, sizeof(answer), &status);
    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_STRING(expected_answer, answer);
    TEST_ASSERT_TRUE(s_client.opened);
    TEST_ASSERT_TRUE(s_client.closed);
    TEST_ASSERT_EQUAL_INT((int)expected_length, s_client.open_length);
    TEST_ASSERT_EQUAL_UINT(expected_length, s_client.written);
    TEST_ASSERT_EQUAL_UINT(expected_length, s_client.body_written);
    TEST_ASSERT_EQUAL_MEMORY(expected, s_client.body, expected_length);
    TEST_ASSERT_TRUE(s_client.write_calls > 1);
    TEST_ASSERT_TRUE(s_client.max_write <= 256);

    /* Non-stream JSON body larger than the initial 1 KiB staging buffer. */
    static char long_json[2400];
    (void)snprintf(long_json, sizeof(long_json),
                   "  {\"choices\":[{\"message\":{\"content\":\"%s\"}}]}",
                   long_content);
    s_client.response = long_json;
    s_client.response_length = strlen(long_json);
    answer[0] = '\0';
    status = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_test_chat(&config, true, input, answer, sizeof(answer), &status));
    TEST_ASSERT_EQUAL_STRING(long_content, answer);
    TEST_ASSERT_EQUAL_INT(200, status);
    free(expected);
    ykv_llm_test_wipe(&config);
}

/* A request write failure must stop the call before headers are fetched,
 * report an error and leave the answer empty. */
static void test_llm_stream_write_failure(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    char prompt[800];
    memset(prompt, 'p', sizeof(prompt) - 1U);
    prompt[sizeof(prompt) - 1U] = '\0';
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, prompt));
    s_client.response = "{\"choices\":[{\"message\":{\"content\":\"ok\"}}]}";
    s_client.response_length = strlen(s_client.response);
    s_client.fail_write_after = 300;
    char answer[32] = "previous";
    int status = 0;
    const esp_err_t result = ykv_llm_test_chat(
        &config, true, "Merhaba", answer, sizeof(answer), &status);
    TEST_ASSERT_NOT_EQUAL(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(0, status);
    TEST_ASSERT_EQUAL_STRING("", answer);
    TEST_ASSERT_TRUE(s_client.opened);
    TEST_ASSERT_TRUE(s_client.closed);
    ykv_llm_test_wipe(&config);
}

/* The streamed TTS request must match the allocation-free TTS writer, stay in
 * bounded write pieces and fail cleanly when the body cannot be sent. */
static void test_tts_streamed_request_and_write_failure(void)
{
    ykv_llm_test_config_t config;
    make_tts_config(&config);
    config.extra_count = 1U;
    (void)snprintf(config.extras[0].name, sizeof(config.extras[0].name), "user");
    (void)snprintf(config.extras[0].value, sizeof(config.extras[0].value),
                   "yankivo/esp32/main");
    config.extras[0].type = YKV_LLM_TEST_EXTRA_STRING;
    config.extra_count = 2U;
    (void)snprintf(config.extras[1].name, sizeof(config.extras[1].name), "note");
    memset(config.extras[1].value, 'n', sizeof(config.extras[1].value) - 1U);
    config.extras[1].value[sizeof(config.extras[1].value) - 1U] = '\0';
    config.extras[1].type = YKV_LLM_TEST_EXTRA_STRING;
    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    const size_t wav_length = make_tts_wav(wav, sizeof(wav), 0x51U);
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    const char *input = "Merhaba Giray.";
    const size_t request_size = ykv_json_tts_request_size(
        config.model_id, config.voice_id, input, 100U, config.extras,
        config.extra_count);
    TEST_ASSERT_TRUE(request_size > 0U);
    char *expected = (char *)malloc(request_size);
    TEST_ASSERT_NOT_NULL(expected);
    const size_t expected_length = ykv_json_write_tts_request(
        config.model_id, config.voice_id, input, 100U, config.extras,
        config.extra_count, expected, request_size);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(request_size - 1U),
                             (uint32_t)expected_length);
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    int status = 0;
    const esp_err_t result = ykv_tts_test_stream(
        &config, true, input, &status, sink_start, sink_write, &sink);
    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT(44U + TTS_FIXTURE_PCM, sink.bytes);
    TEST_ASSERT_EQUAL_INT((int)expected_length, s_client.open_length);
    TEST_ASSERT_EQUAL_UINT(expected_length, s_client.written);
    TEST_ASSERT_EQUAL_UINT(expected_length, s_client.body_written);
    TEST_ASSERT_EQUAL_MEMORY(expected, s_client.body, expected_length);
    TEST_ASSERT_TRUE(s_client.write_calls > 1);
    TEST_ASSERT_TRUE(s_client.max_write <= 256);
    free(expected);

    /* Both attempts fail while writing the body: no sink start, error out. */
    s_client.piece_count = 4U; /* piece one and its retry; extra safety */
    for (size_t i = 0U; i < 4U; ++i) {
        s_client.piece_bodies[i] = "";
        s_client.piece_status[i] = 200;
        s_client.piece_fail_write_after[i] = 0;
    }
    memset(&sink, 0, sizeof(sink));
    status = 0;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, ykv_tts_test_stream(
        &config, true, input, &status, sink_start, sink_write, &sink));
    TEST_ASSERT_EQUAL_UINT(0U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(0U, sink.bytes);
    TEST_ASSERT_EQUAL_UINT(2U, s_client.piece_index);
    ykv_llm_test_wipe(&config);
}



typedef struct {
    char text[128];
    size_t used;
    size_t calls;
} delta_capture_t;

static bool capture_delta(const char *text, size_t length, void *ctx)
{
    delta_capture_t *capture = (delta_capture_t *)ctx;
    if (capture->used + length >= sizeof(capture->text)) return false;
    memcpy(capture->text + capture->used, text, length);
    capture->used += length;
    capture->text[capture->used] = '\0';
    ++capture->calls;
    return true;
}

/* STT SSE fixture: transcript deltas reach the callback as they arrive, the
 * final text matches the JSON path hygiene, and the multipart body carries the
 * stream=true text field. */
static void test_stt_sse_stream_delta(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    wav_reader_t reader = {s_wav, sizeof(s_wav), 0U, 0U, 0U};
    static const char sse[] =
        "event: transcript.text.delta\r\n"
        "data: {\"type\":\"transcript.text.delta\",\"delta\":\"Mer\"}\r\n\r\n"
        "event: transcript.text.delta\r\n"
        "data: {\"type\":\"transcript.text.delta\",\"delta\":\"haba \"}\r\n\r\n"
        "event: transcript.text.done\r\n"
        "data: {\"type\":\"transcript.text.done\",\"text\":\"Merhaba\"}\r\n\r\n"
        "data: [DONE]\r\n\r\n";
    s_client.response = sse;
    s_client.response_length = strlen(sse);
    char text[64] = "";
    int status = 0;
    size_t pcm_bytes = 0U;
    delta_capture_t capture;
    memset(&capture, 0, sizeof(capture));
    const esp_err_t result = ykv_stt_test_transcribe_stream_ex(
        &config, true, 1024U * 1024U, read_wav, &reader, text, sizeof(text), &status,
        &pcm_bytes, capture_delta, &capture);
    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_STRING("Merhaba", text);
    TEST_ASSERT_EQUAL_STRING("Merhaba ", capture.text);
    TEST_ASSERT_EQUAL_UINT(2U, capture.calls);
    uint8_t payload[2048];
    bool terminated = false;
    const size_t payload_length = decode_chunked(
        s_client.body, s_client.body_written, payload, sizeof(payload),
        &terminated);
    TEST_ASSERT_TRUE(terminated);
    TEST_ASSERT_TRUE(payload_length > 0U);
    static const char stream_field[] = "name=\"stream\"\r\n\r\ntrue";
    TEST_ASSERT_NOT_NULL(find_bytes(payload, payload_length,
                                    (const uint8_t *)stream_field,
                                    sizeof(stream_field) - 1U));
    ykv_llm_test_wipe(&config);
}

/* Early streaming transport: the STT multipart body is chunked and ends with
 * the final zero chunk; the LLM request body starts with only the JSON head
 * until text is appended, then exactly matches the whole writer after the tail.
 * The TTS stream request body does the same with stream_format:"sse". */
static void test_early_stream_request_bodies(void)
{
    ykv_llm_test_config_t config;
    make_config(&config);
    (void)snprintf(config.model_id, sizeof(config.model_id), "model");
    config.extra_count = 1U;
    (void)snprintf(config.extras[0].name, sizeof(config.extras[0].name), "user");
    (void)snprintf(config.extras[0].value, sizeof(config.extras[0].value), "u");
    config.extras[0].type = YKV_LLM_TEST_EXTRA_STRING;

    /* LLM stream request: open with head, append text, tail+end, read SSE. */
    ykv_llm_stream_request_t *llm =
        ykv_llm_stream_begin(&config, "", NULL, NULL, NULL);
    delta_capture_t llm_capture;
    memset(&llm_capture, 0, sizeof(llm_capture));
    TEST_ASSERT_NOT_NULL(llm);
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_stream_text(llm, "Merhaba \"d\u00fcnya\"", strlen("Merhaba \"d\u00fcnya\"")));
    TEST_ASSERT_EQUAL_INT(-1, s_client.open_length);
    static const char llm_sse[] =
        "data: {\"choices\":[{\"delta\":{\"content\":\"Mer\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"haba\"}}]}\n\n"
        "data: [DONE]\n\n";
    s_client.response = llm_sse;
    s_client.response_length = strlen(llm_sse);
    char answer[64] = "";
    int status = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_llm_stream_run(llm, answer, sizeof(answer), capture_delta,
                           &llm_capture));
    TEST_ASSERT_EQUAL_STRING("Merhaba", answer);
    TEST_ASSERT_EQUAL_STRING("Merhaba", llm_capture.text);
    TEST_ASSERT_EQUAL_UINT(2U, llm_capture.calls);
    (void)status;
    uint8_t decoded[2048];
    bool terminated = false;
    const size_t decoded_length = decode_chunked(
        s_client.body, s_client.body_written, decoded, sizeof(decoded), &terminated);
    TEST_ASSERT_TRUE(terminated);
    const size_t expected_size = ykv_json_llm_request_size(
        "model", NULL, "Merhaba \"d\u00fcnya\"", config.extras, 1U);
    TEST_ASSERT_EQUAL_UINT(expected_size - 1U, decoded_length);
    decoded[decoded_length] = '\0';
    char expected[512];
    const size_t expected_written = ykv_json_write_llm_request(
        "model", NULL, "Merhaba \"d\u00fcnya\"", config.extras, 1U,
        expected, sizeof(expected));
    TEST_ASSERT_EQUAL_UINT(expected_written, decoded_length);
    TEST_ASSERT_EQUAL_MEMORY(expected, decoded, decoded_length);
    ykv_llm_stream_free(llm);

    /* TTS stream request: head on first text, tail+end on run; SSE audio
     * arrives as speech.audio.delta and reaches the sink as synthetic WAV. */
    ykv_llm_test_config_t tts_cfg;
    make_tts_config(&tts_cfg);
    tts_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    ykv_tts_stream_request_t *tts = ykv_tts_stream_begin(
        &tts_cfg, NULL, sink_start, sink_write, &sink);
    TEST_ASSERT_NOT_NULL(tts);
    TEST_ASSERT_EQUAL_INT(ESP_OK,
        ykv_tts_stream_text(tts, "Merhaba", 7U));
    static const char tts_sse[] =
        "event: speech.audio.delta\r\n"
        "data: {\"type\":\"speech.audio.delta\",\"audio\":\"EPAg4DDQQMA=\"}\r\n\r\n"
        "event: speech.audio.done\r\n"
        "data: {\"type\":\"speech.audio.done\"}\r\n\r\n";
    s_client.response = tts_sse;
    s_client.response_length = strlen(tts_sse);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ykv_tts_stream_run(tts));
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(44U + 8U, sink.bytes);
    const size_t tts_request_size = ykv_json_tts_request_size(
        tts_cfg.model_id, tts_cfg.voice_id, "Merhaba", 100U,
        tts_cfg.extras, tts_cfg.extra_count);
    TEST_ASSERT_TRUE(tts_request_size > 0U);
    char *tts_expected = (char *)malloc(tts_request_size);
    TEST_ASSERT_NOT_NULL(tts_expected);
    TEST_ASSERT_TRUE(ykv_json_write_tts_request(
        tts_cfg.model_id, tts_cfg.voice_id, "Merhaba", 100U, tts_cfg.extras,
        tts_cfg.extra_count, tts_expected, tts_request_size) ==
        tts_request_size - 1U);
    bool tts_terminated = false;
    const size_t tts_decoded_length = decode_chunked(
        s_client.body, s_client.body_written, decoded, sizeof(decoded),
        &tts_terminated);
    TEST_ASSERT_TRUE(tts_terminated);
    TEST_ASSERT_EQUAL_UINT(tts_request_size - 1U, tts_decoded_length);
    TEST_ASSERT_EQUAL_MEMORY(tts_expected, decoded, tts_decoded_length);
    free(tts_expected);
    ykv_tts_stream_free(tts);
    ykv_llm_test_wipe(&tts_cfg);
    ykv_llm_test_wipe(&config);
}

typedef struct {
    size_t starts;
    size_t finishes;
    uint8_t bytes[256];
    size_t used;
} direct_sink_t;

static esp_err_t direct_start(void *ctx)
{
    direct_sink_t *sink = (direct_sink_t *)ctx;
    ++sink->starts;
    return ESP_OK;
}

static esp_err_t direct_write(void *opaque, const uint8_t *data, size_t length)
{
    direct_sink_t *sink = (direct_sink_t *)opaque;
    if (sink->used + length > sizeof(sink->bytes)) return ESP_FAIL;
    memcpy(sink->bytes + sink->used, data, length);
    sink->used += length;
    return ESP_OK;
}

static esp_err_t direct_finish(void *ctx)
{
    direct_sink_t *sink = (direct_sink_t *)ctx;
    ++sink->finishes;
    return ESP_OK;
}

static void test_direct_speak_playback_gain(void)
{
    ykv_app_config_t app;
    ykv_app_config_defaults(&app);
    (void)snprintf(app.tts.base_url, sizeof(app.tts.base_url),
                   "http://192.168.2.10:5151/v1");
    (void)snprintf(app.tts.model_id, sizeof(app.tts.model_id), "tts-test");
    (void)snprintf(app.voice_id, sizeof(app.voice_id), "alloy");
    (void)snprintf(app.tts.authorization_value,
                   sizeof(app.tts.authorization_value), "/tts-token");
    app.tts.timeout_s = 30U;
    app.tts_speed_x100 = 100U;

    static uint8_t wav[44U + TTS_FIXTURE_PCM];
    const size_t wav_length = make_tts_wav(wav, sizeof(wav), 0x21U);
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    direct_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    const esp_err_t result = ykv_direct_speak(
        &app, "Merhaba", 200U, direct_start, direct_write, direct_finish,
        &sink);
    TEST_ASSERT_EQUAL_INT(ESP_OK, result);
    TEST_ASSERT_EQUAL_UINT(1U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(1U, sink.finishes);
    /* 48 kHz mono source: 4 PCM frames, each emitted as one 48 kHz frame
     * (8 bytes, 32-bit stereo slots). The WAV header is consumed. */
    TEST_ASSERT_EQUAL_UINT(TTS_FIXTURE_PCM * 4U, sink.used);
    const uint8_t *frames = sink.bytes;
    for (size_t i = 0U; i < TTS_FIXTURE_PCM / 2U; ++i) {
        const size_t offset = i * 8U;
        TEST_ASSERT_EQUAL_UINT8(0U, frames[offset]);
        TEST_ASSERT_EQUAL_UINT8(0U, frames[offset + 1U]);
        TEST_ASSERT_EQUAL_UINT8(0x42U, frames[offset + 2U]);
        TEST_ASSERT_EQUAL_UINT8(0x42U, frames[offset + 3U]);
        TEST_ASSERT_EQUAL_UINT8(0U, frames[offset + 4U]);
        TEST_ASSERT_EQUAL_UINT8(0U, frames[offset + 5U]);
        TEST_ASSERT_EQUAL_UINT8(0x42U, frames[offset + 6U]);
        TEST_ASSERT_EQUAL_UINT8(0x42U, frames[offset + 7U]);
    }
    /* Out-of-range gain is rejected before playback starts or finishes. */
    memset(&sink, 0, sizeof(sink));
    s_client.response = (const char *)wav;
    s_client.response_length = wav_length;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, ykv_direct_speak(
        &app, "Merhaba", 49U, direct_start, direct_write, direct_finish,
        &sink));
    TEST_ASSERT_EQUAL_UINT(0U, sink.starts);
    TEST_ASSERT_EQUAL_UINT(0U, sink.finishes);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, ykv_direct_speak(
        &app, "Merhaba", 401U, direct_start, direct_write, direct_finish,
        &sink));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_direct_speak_playback_gain);
    RUN_TEST(test_stt_headers_and_streaming_body);
    RUN_TEST(test_stt_upstream_status_is_reported);
    RUN_TEST(test_stt_rejects_bad_wav_length);
    RUN_TEST(test_stt_stops_after_audio_read_failure);
    RUN_TEST(test_stt_stream_chunked_unknown_length);
    RUN_TEST(test_stt_stream_reports_upstream_status);
    RUN_TEST(test_llm_extra_fields_in_body);
    RUN_TEST(test_llm_streamed_request_and_sse_answer);
    RUN_TEST(test_llm_stream_write_failure);
    RUN_TEST(test_tts_streamed_request_and_write_failure);
    RUN_TEST(test_stt_extra_form_field_in_body);
    RUN_TEST(test_tts_stream_single_piece);
    RUN_TEST(test_tts_stream_openai_pcm);
    RUN_TEST(test_tts_stream_pcm_midstream_failure);
    RUN_TEST(test_tts_stream_invalid_riff_is_rejected);
    RUN_TEST(test_tts_stream_raw_input_is_not_rewritten);
    RUN_TEST(test_tts_stream_keeps_started_stream_on_midstream_failure);
    RUN_TEST(test_tts_stream_sends_whole_answer_in_one_request);
    RUN_TEST(test_tts_stream_first_piece_failure_is_reported);
    RUN_TEST(test_tts_stream_retries_piece_once);
    RUN_TEST(test_early_stream_request_bodies);
    RUN_TEST(test_stt_sse_stream_delta);
    return UNITY_END();
}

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

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MOCK_URL_MAX 256U
#define MOCK_HEADERS_MAX 12U
#define MOCK_VALUE_MAX 160U
#define MOCK_BODY_MAX 4096U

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
};

static struct esp_http_client s_client;

static void reset_client(void)
{
    memset(&s_client, 0, sizeof(s_client));
    s_client.status = 200;
    s_client.fail_open = -1;
    s_client.fail_write_after = -1;
}

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    /* Request-scoped state only: the test pre-loads the response body and the
     * upstream status before calling the production function. */
    memset(s_client.url, 0, sizeof(s_client.url));
    memset(s_client.headers, 0, sizeof(s_client.headers));
    memset(s_client.body, 0, sizeof(s_client.body));
    s_client.header_count = 0U;
    s_client.open_length = 0;
    s_client.written = 0U;
    s_client.body_written = 0U;
    s_client.response_position = 0U;
    s_client.opened = false;
    s_client.closed = false;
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

int esp_http_client_read(esp_http_client_handle_t client, char *buffer, int len)
{
    if (client == NULL || buffer == NULL || len < 0) return -1;
    const size_t remaining = client->response_length - client->response_position;
    const size_t count = remaining < (size_t)len ? remaining : (size_t)len;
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
    memset(config, 0, sizeof(*config));
    config->schema = YKV_LLM_TEST_SCHEMA_VERSION;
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
        &config, true, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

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
    TEST_ASSERT_EQUAL_STRING("application/json", accept);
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
        &config, true, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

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
                          ykv_stt_test_transcribe(&config, true, 43U, read_wav,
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
        &config, true, sizeof(s_wav), read_wav, &reader, text, sizeof(text), &status);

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
        &config, true, read_wav, &reader, text, sizeof(text), &status,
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
        &config, true, read_wav, &reader, text, sizeof(text), &status,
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
    TEST_ASSERT_NOT_NULL(strstr(body, "\"stream\":false"));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"content\":\"Merhaba\""));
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
        ykv_stt_test_transcribe(&config, true, sizeof(s_wav), read_wav, &reader,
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

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_stt_headers_and_streaming_body);
    RUN_TEST(test_stt_upstream_status_is_reported);
    RUN_TEST(test_stt_rejects_bad_wav_length);
    RUN_TEST(test_stt_stops_after_audio_read_failure);
    RUN_TEST(test_stt_stream_chunked_unknown_length);
    RUN_TEST(test_stt_stream_reports_upstream_status);
    RUN_TEST(test_llm_extra_fields_in_body);
    RUN_TEST(test_stt_extra_form_field_in_body);
    return UNITY_END();
}

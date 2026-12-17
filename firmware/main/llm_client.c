#include "llm_client.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "json_protocol.h"
#include "wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_PART_BUFFER 2048U
#define HTTP_STATUS_ERROR (ESP_ERR_HTTP_BASE + 0x40)
#define TTS_STREAM_CHUNK 4096U

/* Never log provider bodies, URLs or authorization values. */
static esp_err_t init_client(esp_http_client_handle_t *out,
                             const ykv_service_config_t *service,
                             bool allow_insecure_http, const char *suffix,
                             const char *content_type, const char *accept)
{
    char url[APP_CONFIG_BASE_URL_MAX + 48U];
    if (!ykv_app_config_endpoint(service, allow_insecure_http, suffix, url, sizeof(url))) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_http_client_config_t configuration = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = (int)service->timeout_s * 1000,
        .disable_auto_redirect = true,
        .max_redirection_count = 0,
        .max_authorization_retries = 0,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    *out = esp_http_client_init(&configuration);
    if (*out == NULL) return ESP_ERR_NO_MEM;
    esp_err_t result = esp_http_client_set_header(*out, "Authorization",
                                                   service->authorization_value);
    if (result == ESP_OK) result = esp_http_client_set_header(*out, "Accept", accept);
    if (result == ESP_OK) result = esp_http_client_set_header(*out, "Content-Type", content_type);
    if (result != ESP_OK) {
        (void)esp_http_client_cleanup(*out);
        *out = NULL;
        return result;
    }
    return ESP_OK;
}

static esp_err_t write_all(esp_http_client_handle_t client, const uint8_t *data, size_t length)
{
    size_t position = 0U;
    while (position < length) {
        const size_t remaining = length - position;
        const int amount = remaining > INT32_MAX ? INT32_MAX : (int)remaining;
        const int written = esp_http_client_write(client, (const char *)data + position, amount);
        if (written <= 0) return ESP_ERR_HTTP_WRITE_DATA;
        position += (size_t)written;
    }
    return ESP_OK;
}

/* Retain a bounded body even if headers and initial payload arrive together. */
static esp_err_t read_response(esp_http_client_handle_t client, uint8_t *buffer,
                               size_t maximum, size_t *response_length)
{
    const int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) return HTTP_STATUS_ERROR;
    const int64_t content_length = esp_http_client_get_content_length(client);
    if (content_length >= 0 && (uint64_t)content_length > maximum) return ESP_ERR_INVALID_SIZE;
    size_t used = 0U;
    for (;;) {
        /* The +1 byte is reserved for NUL; an excess byte is never written to
         * buffer[maximum + 1]. This accepts exactly maximum bytes, then EOF. */
        uint8_t excess;
        const bool probe = used == maximum;
        void *destination = !probe ? (void *)(buffer + used) : (void *)&excess;
        const int got = esp_http_client_read(client, (char *)destination,
                                             !probe ? (int)(maximum - used) : 1);
        if (got < 0) return ESP_FAIL;
        if (got == 0) break;
        if (probe) return ESP_ERR_INVALID_SIZE;
        used += (size_t)got;
    }
    if (used == 0U || !esp_http_client_is_complete_data_received(client)) return ESP_FAIL;
    buffer[used] = 0U;
    *response_length = used;
    return ESP_OK;
}

static esp_err_t post_request(esp_http_client_handle_t client, const uint8_t *body,
                              size_t length, uint8_t *response, size_t maximum,
                              size_t *response_length)
{
    if (length > INT32_MAX) return ESP_ERR_INVALID_SIZE;
    esp_err_t result = esp_http_client_open(client, (int)length);
    if (result == ESP_OK) result = write_all(client, body, length);
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) result = read_response(client, response, maximum, response_length);
    (void)esp_http_client_close(client);
    return result;
}

/* Bounded answer reader used by the test panel: accepts a non-stream JSON body
 * (bounded) or incrementally consumes OpenAI-compatible SSE even when the
 * provider streams despite stream:false. Raw chunks are never retained. */
static esp_err_t read_llm_answer(esp_http_client_handle_t client,
                                 char *answer, size_t answer_size,
                                 unsigned max_unicode_scalars)
{
    const int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) return HTTP_STATUS_ERROR;
    uint8_t chunk[512];
    int mode = 0; /* 0 = deciding, 1 = JSON body, 2 = SSE */
    uint8_t *json = NULL;
    size_t json_used = 0U;
    char *line = NULL;
    size_t line_used = 0U;
    size_t answer_used = 0U;
    bool sse_done = false;
    esp_err_t result = ESP_OK;
    answer[0] = '\0';
    for (;;) {
        const int got = esp_http_client_read(client, (char *)chunk, (int)sizeof(chunk));
        if (got < 0) {
            result = ESP_FAIL;
            break;
        }
        if (got == 0) break;
        size_t offset = 0U;
        while (offset < (size_t)got && result == ESP_OK && !sse_done) {
            if (mode == 0) {
                const unsigned char c = chunk[offset];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                    ++offset;
                    continue;
                }
                if (c == '{') {
                    mode = 1;
                    json = (uint8_t *)malloc(YKV_HTTP_RESPONSE_MAX + 1U);
                    if (json == NULL) { result = ESP_ERR_NO_MEM; break; }
                } else {
                    mode = 2;
                    line = (char *)malloc(2048U);
                    if (line == NULL) { result = ESP_ERR_NO_MEM; break; }
                }
            } else if (mode == 1) {
                const size_t remaining = (size_t)got - offset;
                if (remaining > YKV_HTTP_RESPONSE_MAX - json_used) {
                    result = ESP_ERR_INVALID_SIZE;
                    break;
                }
                memcpy(json + json_used, chunk + offset, remaining);
                json_used += remaining;
                offset = (size_t)got;
            } else {
                const unsigned char c = chunk[offset++];
                if (c == '\n') {
                    size_t line_length = line_used;
                    if (line_length > 0U && line[line_length - 1U] == '\r') {
                        --line_length;
                    }
                    const ykv_llm_sse_line_status_t fed =
                        ykv_json_feed_llm_sse_line(line, line_length, answer,
                                                   answer_size, &answer_used);
                    line_used = 0U;
                    if (fed == YKV_LLM_SSE_INVALID) {
                        result = HTTP_STATUS_ERROR;
                        break;
                    }
                    if (fed == YKV_LLM_SSE_DONE) {
                        sse_done = true;
                        break;
                    }
                } else {
                    if (line_used >= 2048U) {
                        result = ESP_ERR_INVALID_SIZE;
                        break;
                    }
                    line[line_used++] = (char)c;
                }
            }
        }
        if (result != ESP_OK || sse_done) break;
    }
    if (result == ESP_OK) {
        if (mode == 0) {
            result = ESP_FAIL;
        } else if (mode == 1) {
            if (!esp_http_client_is_complete_data_received(client)) {
                result = ESP_FAIL;
            } else {
                json[json_used] = 0U;
                if (!ykv_json_extract_llm_answer((const char *)json, json_used,
                                                 answer, answer_size,
                                                 max_unicode_scalars)) {
                    result = HTTP_STATUS_ERROR;
                }
            }
        } else {
            if (!sse_done && line_used > 0U) {
                size_t line_length = line_used;
                if (line[line_length - 1U] == '\r') --line_length;
                if (ykv_json_feed_llm_sse_line(line, line_length, answer,
                                               answer_size, &answer_used) ==
                    YKV_LLM_SSE_INVALID) {
                    result = HTTP_STATUS_ERROR;
                }
            }
            if (result == ESP_OK) {
                if (!sse_done && !esp_http_client_is_complete_data_received(client)) {
                    result = ESP_FAIL;
                } else if (answer_used == 0U ||
                           !ykv_json_llm_text_valid(answer, max_unicode_scalars)) {
                    result = HTTP_STATUS_ERROR;
                }
            }
        }
    }
    if (result != ESP_OK) answer[0] = '\0';
    if (line != NULL) {
        memset(line, 0, 2048U);
        free(line);
    }
    if (json != NULL) {
        memset(json, 0, YKV_HTTP_RESPONSE_MAX + 1U);
        free(json);
    }
    return result;
}

esp_err_t ykv_direct_transcribe(const ykv_app_config_t *config,
                                const uint8_t *wav, size_t wav_length,
                                char *text, size_t text_size)
{
    if (config == NULL || wav == NULL || wav_length > config->stt_max_upload_bytes ||
        wav_length > APP_CONFIG_STT_UPLOAD_MAX || text == NULL || text_size < 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t sizes[YKV_STT_MULTIPART_PARTS];
    uint8_t (*parts)[JSON_PART_BUFFER] = calloc(YKV_STT_MULTIPART_PARTS - 1U,
                                                JSON_PART_BUFFER);
    size_t total = 0U;
    if (parts == NULL) return ESP_ERR_NO_MEM;
    for (size_t i = 0; i < YKV_STT_MULTIPART_PARTS; ++i) {
        sizes[i] = ykv_json_append_stt_part(i == 3U ? NULL : parts[i > 3U ? 3U : i],
                                            i == 3U ? 0U : JSON_PART_BUFFER,
                                            i, wav, wav_length,
                                            config->stt.model_id, config->language);
        if (sizes[i] == 0U || total > INT32_MAX - sizes[i]) {
            free(parts);
            return ESP_ERR_INVALID_SIZE;
        }
        total += sizes[i];
    }
    char content_type[72];
    esp_http_client_handle_t client = NULL;
    (void)snprintf(content_type, sizeof(content_type), "multipart/form-data; boundary=%s",
                   ykv_stt_multipart_boundary);
    esp_err_t result = init_client(&client, &config->stt, config->network.allow_insecure_http,
                                   "/audio/transcriptions", content_type, "application/json");
    if (result == ESP_OK) result = esp_http_client_open(client, (int)total);
    for (size_t i = 0; i < YKV_STT_MULTIPART_PARTS && result == ESP_OK; ++i) {
        result = write_all(client, i == 3U ? wav : parts[i > 3U ? 3U : i], sizes[i]);
    }
    uint8_t *response = malloc(YKV_HTTP_RESPONSE_MAX + 1U);
    if (response == NULL) result = ESP_ERR_NO_MEM;
    size_t length = 0U;
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) result = read_response(client, response, YKV_HTTP_RESPONSE_MAX, &length);
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result == ESP_OK && !ykv_json_extract_stt_text((const char *)response, length,
                                                        text, text_size)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) text[0] = '\0';
    free(parts);
    if (response != NULL) {
        memset(response, 0, YKV_HTTP_RESPONSE_MAX + 1U);
        free(response);
    }
    return result;
}

esp_err_t ykv_direct_chat(const ykv_app_config_t *config, const char *text,
                          char *answer, size_t answer_size)
{
    if (config == NULL || text == NULL || answer == NULL || answer_size < 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    char *request = malloc(YKV_HTTP_REQUEST_MAX);
    uint8_t *response = malloc(YKV_HTTP_RESPONSE_MAX + 1U);
    if (request != NULL) request[0] = '\0';
    if (request == NULL || response == NULL) {
        free(request);
        free(response);
        answer[0] = '\0';
        return ESP_ERR_NO_MEM;
    }
    const size_t length = ykv_json_write_llm_request(config->llm.model_id, text,
                                                      request, YKV_HTTP_REQUEST_MAX);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = length == 0U ? ESP_ERR_INVALID_ARG :
        init_client(&client, &config->llm, config->network.allow_insecure_http,
                    "/chat/completions", "application/json", "application/json");
    size_t response_length = 0U;
    if (result == ESP_OK) {
        result = post_request(client, (const uint8_t *)request, length, response,
                              YKV_HTTP_RESPONSE_MAX, &response_length);
    }
    if (client != NULL) (void)esp_http_client_cleanup(client);
    if (result == ESP_OK && !ykv_json_extract_llm_answer_auto(
        (const char *)response, response_length, answer, answer_size, config->llm_max_chars)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) answer[0] = '\0';
    memset(request, 0, YKV_HTTP_REQUEST_MAX);
    memset(response, 0, YKV_HTTP_RESPONSE_MAX + 1U);
    free(request);
    free(response);
    return result;
}

static esp_err_t init_test_client(const ykv_llm_test_config_t *config,
                                  const char *suffix,
                                  const char *content_type, const char *accept,
                                  esp_http_client_handle_t *out)
{
    char url[APP_CONFIG_BASE_URL_MAX + 32U];
    const int written = snprintf(url, sizeof(url), "%s%s", config->base_url, suffix);
    if (written <= 0 || (size_t)written >= sizeof(url)) return ESP_ERR_INVALID_ARG;
    const esp_http_client_config_t http_config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = (int)config->timeout_s * 1000,
        .disable_auto_redirect = true,
        .max_redirection_count = 0,
        .max_authorization_retries = 0,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    *out = esp_http_client_init(&http_config);
    if (*out == NULL) return ESP_ERR_NO_MEM;
    esp_err_t result = esp_http_client_set_header(*out, "Accept", accept);
    if (result == ESP_OK) {
        result = esp_http_client_set_header(*out, "Content-Type", content_type);
    }
    for (size_t i = 0U; result == ESP_OK && i < config->header_count; ++i) {
        result = esp_http_client_set_header(*out, config->headers[i].name,
                                             config->headers[i].value);
    }
    if (result != ESP_OK) {
        (void)esp_http_client_cleanup(*out);
        *out = NULL;
    }
    return result;
}

esp_err_t ykv_llm_test_chat(const ykv_llm_test_config_t *config,
                            bool allow_insecure_http, const char *input,
                            char *answer, size_t answer_size, int *status_out)
{
    if (status_out != NULL) *status_out = 0;
    if (config == NULL || input == NULL || answer == NULL || answer_size < 2U ||
        !ykv_llm_test_config_valid(config, allow_insecure_http)) {
        return ESP_ERR_INVALID_ARG;
    }
    char *request = (char *)malloc(YKV_HTTP_REQUEST_MAX);
    if (request != NULL) request[0] = '\0';
    if (request == NULL) {
        answer[0] = '\0';
        return ESP_ERR_NO_MEM;
    }
    const size_t length = ykv_json_write_llm_request(config->model_id, input,
                                                      request, YKV_HTTP_REQUEST_MAX);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = length == 0U ? ESP_ERR_INVALID_ARG :
        init_test_client(config, "/chat/completions",
                         "application/json", "application/json", &client);
    int status = 0;
    if (result == ESP_OK) result = esp_http_client_open(client, (int)length);
    if (result == ESP_OK) result = write_all(client, (const uint8_t *)request, length);
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) {
        status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        result = read_llm_answer(client, answer, answer_size, APP_CONFIG_TEXT_MAX);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result != ESP_OK) answer[0] = '\0';
    memset(request, 0, YKV_HTTP_REQUEST_MAX);
    free(request);
    return result;
}

/* The STT reply is a small {"text":"..."} object. The 16 KiB LLM response cap
 * does not fit beside the per-request capture arena on this board, so STT uses
 * its own smaller cap. */
#define YKV_STT_RESPONSE_MAX (8U * 1024U)

esp_err_t ykv_stt_test_transcribe(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out)
{
    if (status_out != NULL) *status_out = 0;
    if (text != NULL && text_size > 0U) text[0] = '\0';
    if (config == NULL || read_audio == NULL || text == NULL || text_size < 2U ||
        wav_length < 44U || wav_length > YKV_STT_TEST_MAX_WAV_BYTES ||
        !ykv_stt_test_config_valid(config, allow_insecure_http)) {
        return ESP_ERR_INVALID_ARG;
    }
    char head[1024];
    size_t head_length = 0U;
    for (size_t i = 0U; i < 3U; ++i) {
        const size_t n = ykv_json_append_stt_part(
            head + head_length, sizeof(head) - head_length, i, NULL, 0U,
            config->model_id, config->language);
        if (n == 0U) return ESP_ERR_INVALID_SIZE;
        head_length += n;
    }
    char tail[128];
    const size_t tail_length = ykv_json_append_stt_part(
        tail, sizeof(tail), YKV_STT_MULTIPART_PARTS - 1U, NULL, 0U,
        config->model_id, config->language);
    if (tail_length == 0U ||
        wav_length > (size_t)INT32_MAX - head_length - tail_length) {
        return ESP_ERR_INVALID_SIZE;
    }
    const size_t total_length = head_length + wav_length + tail_length;
    char content_type[72];
    (void)snprintf(content_type, sizeof(content_type),
                   "multipart/form-data; boundary=%s",
                   ykv_stt_multipart_boundary);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config,
                                        "/audio/transcriptions",
                                        content_type, "application/json",
                                        &client);
    if (result == ESP_OK) result = esp_http_client_open(client, (int)total_length);
    if (result == ESP_OK) {
        result = write_all(client, (const uint8_t *)head, head_length);
    }
    if (result == ESP_OK) {
        uint8_t *buffer = (uint8_t *)malloc(2048U);
        if (buffer == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            size_t remaining = wav_length;
            while (remaining > 0U && result == ESP_OK) {
                const size_t capacity = remaining < 2048U ? remaining : 2048U;
                size_t received = 0U;
                if (!read_audio(read_ctx, buffer, capacity, &received) ||
                    received == 0U || received > capacity) {
                    result = ESP_FAIL;
                    break;
                }
                result = write_all(client, buffer, received);
                remaining -= received;
            }
            memset(buffer, 0, 2048U);
            free(buffer);
        }
    }
    if (result == ESP_OK) {
        result = write_all(client, (const uint8_t *)tail, tail_length);
    }
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    uint8_t *response = NULL;
    size_t response_length = 0U;
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        response = (uint8_t *)malloc(YKV_STT_RESPONSE_MAX + 1U);
        if (response == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            result = read_response(client, response, YKV_STT_RESPONSE_MAX,
                                   &response_length);
        }
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result == ESP_OK &&
        !ykv_json_extract_stt_text((const char *)response, response_length,
                                   text, text_size)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) text[0] = '\0';
    if (response != NULL) {
        memset(response, 0, YKV_STT_RESPONSE_MAX + 1U);
        free(response);
    }
    return result;
}

#define YKV_STT_STREAM_CHUNK 2048U

/* One HTTP/1.1 chunk: hex length, payload, CRLF. esp_http_client_open(client,
 * -1) selects Transfer-Encoding: chunked but does not frame writes, so the
 * framing is emitted here. */
static esp_err_t write_chunk(esp_http_client_handle_t client,
                             const uint8_t *data, size_t length)
{
    char prefix[16];
    const int n = snprintf(prefix, sizeof(prefix), "%x\r\n", (unsigned)length);
    if (n <= 0 || (size_t)n >= sizeof(prefix)) return ESP_ERR_INVALID_SIZE;
    esp_err_t result = write_all(client, (const uint8_t *)prefix, (size_t)n);
    if (result == ESP_OK && length != 0U) {
        result = write_all(client, data, length);
    }
    if (result == ESP_OK) {
        result = write_all(client, (const uint8_t *)"\r\n", 2U);
    }
    return result;
}

/* Same multipart request as ykv_stt_test_transcribe(), but the PCM length is
 * not known before the capture ends: the body is uploaded with chunked
 * transfer encoding and a WAV header whose size fields are the conventional
 * 0xFFFFFFFF "read to EOF" marker. read_pcm() blocks until the next block is
 * captured and returns false once the capture is complete. */
esp_err_t ykv_stt_test_transcribe_stream(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out)
{
    if (status_out != NULL) *status_out = 0;
    if (pcm_bytes_out != NULL) *pcm_bytes_out = 0U;
    if (text != NULL && text_size > 0U) text[0] = '\0';
    if (config == NULL || read_pcm == NULL || text == NULL || text_size < 2U ||
        !ykv_stt_test_config_valid(config, allow_insecure_http)) {
        return ESP_ERR_INVALID_ARG;
    }
    char head[1024];
    size_t head_length = 0U;
    for (size_t i = 0U; i < 3U; ++i) {
        const size_t n = ykv_json_append_stt_part(
            head + head_length, sizeof(head) - head_length, i, NULL, 0U,
            config->model_id, config->language);
        if (n == 0U) return ESP_ERR_INVALID_SIZE;
        head_length += n;
    }
    /* The file part continues with the 44-byte WAV header; part 3 in the
     * buffered call carries the header and PCM together. */
    if (sizeof(head) - head_length < YKV_WAV_HEADER_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    ykv_wav_write_streaming_header((uint8_t *)head + head_length);
    head_length += YKV_WAV_HEADER_BYTES;
    char tail[128];
    const size_t tail_length = ykv_json_append_stt_part(
        tail, sizeof(tail), YKV_STT_MULTIPART_PARTS - 1U, NULL, 0U,
        config->model_id, config->language);
    if (tail_length == 0U) return ESP_ERR_INVALID_SIZE;
    char content_type[72];
    (void)snprintf(content_type, sizeof(content_type),
                   "multipart/form-data; boundary=%s",
                   ykv_stt_multipart_boundary);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/audio/transcriptions",
                                        content_type, "application/json",
                                        &client);
    if (result == ESP_OK) result = esp_http_client_open(client, -1);
    if (result == ESP_OK) {
        result = write_chunk(client, (const uint8_t *)head, head_length);
    }
    uint8_t *buffer = NULL;
    size_t pcm_bytes = 0U;
    if (result == ESP_OK) {
        buffer = (uint8_t *)malloc(YKV_STT_STREAM_CHUNK);
        if (buffer == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            for (;;) {
                size_t received = 0U;
                if (!read_pcm(read_ctx, buffer, YKV_STT_STREAM_CHUNK,
                              &received)) {
                    break;
                }
                if (received == 0U) break;
                if (received > YKV_STT_STREAM_CHUNK ||
                    pcm_bytes > YKV_STT_TEST_MAX_WAV_BYTES -
                                     YKV_WAV_HEADER_BYTES - received) {
                    result = ESP_ERR_INVALID_SIZE;
                    break;
                }
                result = write_chunk(client, buffer, received);
                if (result != ESP_OK) break;
                pcm_bytes += received;
            }
        }
    }
    if (buffer != NULL) {
        memset(buffer, 0, YKV_STT_STREAM_CHUNK);
        free(buffer);
    }
    if (result == ESP_OK) {
        result = write_chunk(client, (const uint8_t *)tail, tail_length);
    }
    if (result == ESP_OK) {
        static const char final_chunk[] = "0\r\n\r\n";
        result = write_all(client, (const uint8_t *)final_chunk,
                           sizeof(final_chunk) - 1U);
    }
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    uint8_t *response = NULL;
    size_t response_length = 0U;
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        response = (uint8_t *)malloc(YKV_STT_RESPONSE_MAX + 1U);
        if (response == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            result = read_response(client, response, YKV_STT_RESPONSE_MAX,
                                   &response_length);
        }
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (pcm_bytes_out != NULL) *pcm_bytes_out = pcm_bytes;
    if (result == ESP_OK &&
        !ykv_json_extract_stt_text((const char *)response, response_length,
                                   text, text_size)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) text[0] = '\0';
    if (response != NULL) {
        memset(response, 0, YKV_STT_RESPONSE_MAX + 1U);
        free(response);
    }
    return result;
}

esp_err_t ykv_tts_test_stream(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    const char *input, int *status_out,
    esp_err_t (*start)(void *ctx),
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length),
    void *ctx)
{
    if (status_out != NULL) *status_out = 0;
    if (config == NULL || input == NULL || start == NULL || write == NULL ||
        !ykv_tts_test_config_valid(config, allow_insecure_http)) {
        return ESP_ERR_INVALID_ARG;
    }
    char *request = (char *)malloc(YKV_HTTP_REQUEST_MAX);
    if (request == NULL) return ESP_ERR_NO_MEM;
    request[0] = '\0';
    const size_t length = ykv_json_write_tts_request(
        config->model_id, config->voice_id, input, 100U, APP_CONFIG_TEXT_MAX,
        request, YKV_HTTP_REQUEST_MAX);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = length == 0U ? ESP_ERR_INVALID_ARG :
        init_test_client(config, "/audio/speech",
                         "application/json", "audio/wav", &client);
    if (result == ESP_OK) result = esp_http_client_open(client, (int)length);
    if (result == ESP_OK) result = write_all(client, (const uint8_t *)request, length);
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        uint8_t *out = (uint8_t *)malloc(TTS_STREAM_CHUNK);
        if (out == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            uint8_t chunk[512];
            uint8_t prefix[12];
            size_t prefix_used = 0U;
            size_t buffered = 0U;
            size_t total = 0U;
            bool started = false;
            for (;;) {
                const int got = esp_http_client_read(client, (char *)chunk,
                                                     (int)sizeof(chunk));
                if (got < 0) { result = ESP_FAIL; break; }
                if (got == 0) break;
                total += (size_t)got;
                size_t offset = 0U;
                if (!started) {
                    while (offset < (size_t)got && prefix_used < sizeof(prefix)) {
                        prefix[prefix_used++] = chunk[offset++];
                    }
                    if (prefix_used == sizeof(prefix)) {
                        if (memcmp(prefix, "RIFF", 4U) != 0 ||
                            memcmp(prefix + 8U, "WAVE", 4U) != 0) {
                            result = HTTP_STATUS_ERROR;
                            break;
                        }
                        result = start(ctx);
                        if (result != ESP_OK) break;
                        started = true;
                        memcpy(out, prefix, sizeof(prefix));
                        buffered = sizeof(prefix);
                    }
                }
                while (started && offset < (size_t)got) {
                    size_t space = TTS_STREAM_CHUNK - buffered;
                    size_t remaining = (size_t)got - offset;
                    const size_t take = remaining < space ? remaining : space;
                    memcpy(out + buffered, chunk + offset, take);
                    buffered += take;
                    offset += take;
                    if (buffered == TTS_STREAM_CHUNK) {
                        result = write(ctx, out, buffered);
                        if (result != ESP_OK) break;
                        buffered = 0U;
                    }
                }
                if (result != ESP_OK) break;
            }
            if (result == ESP_OK && started && buffered > 0U) {
                result = write(ctx, out, buffered);
            }
            if (result == ESP_OK) {
                if (total == 0U || !started) result = HTTP_STATUS_ERROR;
                else if (!esp_http_client_is_complete_data_received(client)) result = ESP_FAIL;
            }
            free(out);
        }
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    memset(request, 0, YKV_HTTP_REQUEST_MAX);
    free(request);
    return result;
}

typedef struct {
    esp_err_t (*start)(void *ctx);
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length);
    void *context;
    esp_err_t result;
    bool begun;
} playback_t;

static bool play(const uint8_t *data, size_t length, void *opaque)
{
    playback_t *playback = opaque;
    if (playback->result != ESP_OK) return false;
    if (!playback->begun) {
        playback->result = playback->start(playback->context);
        playback->begun = playback->result == ESP_OK;
    }
    if (playback->result == ESP_OK) {
        playback->result = playback->write(playback->context, data, length);
    }
    return playback->result == ESP_OK;
}

esp_err_t ykv_direct_speak(const ykv_app_config_t *config, const char *answer,
                           esp_err_t (*start_playback)(void *ctx),
                           esp_err_t (*write_playback)(void *ctx, const uint8_t *data,
                                                       size_t length),
                           esp_err_t (*finish_playback)(void *ctx), void *ctx)
{
    playback_t playback = {start_playback, write_playback, ctx, ESP_OK, false};
    if (config == NULL || answer == NULL || start_playback == NULL ||
        write_playback == NULL || finish_playback == NULL) return ESP_ERR_INVALID_ARG;
    char *request = malloc(YKV_HTTP_REQUEST_MAX);
    uint8_t *response = malloc(YKV_TTS_RESPONSE_MAX + 1U);
    uint8_t *decode = malloc(YKV_TTS_DECODE_BUFFER_BYTES);
    if (request == NULL || response == NULL || decode == NULL) {
        free(request);
        free(response);
        free(decode);
        (void)finish_playback(ctx);
        return ESP_ERR_NO_MEM;
    }
    const size_t request_length = ykv_json_write_tts_request(
        config->tts.model_id, config->voice_id, answer, config->tts_speed_x100,
        config->tts_max_chars, request, YKV_HTTP_REQUEST_MAX);
    esp_http_client_handle_t client = NULL;
    if (request_length == 0U) playback.result = ESP_ERR_INVALID_ARG;
    if (playback.result == ESP_OK) {
        playback.result = init_client(&client, &config->tts, config->network.allow_insecure_http,
                                      "/audio/speech", "application/json", "audio/wav");
    }
    size_t response_length = 0U;
    if (playback.result == ESP_OK) {
        playback.result = post_request(client, (const uint8_t *)request, request_length,
                                       response, YKV_TTS_RESPONSE_MAX, &response_length);
    }
    if (client != NULL) (void)esp_http_client_cleanup(client);
    if (playback.result == ESP_OK) {
        ykv_wav_info_t info;
        if (!ykv_wav_parse(response, response_length, &info)) playback.result = HTTP_STATUS_ERROR;
    }
    size_t written = 0U;
    if (playback.result == ESP_OK && !ykv_wav_play_blocks(
        response, response_length, play, &playback, decode, YKV_TTS_DECODE_BUFFER_BYTES,
        &written) && playback.result == ESP_OK) playback.result = ESP_FAIL;
    const esp_err_t finished = finish_playback(ctx);
    if (playback.result == ESP_OK && (finished != ESP_OK || written == 0U)) playback.result = ESP_FAIL;
    memset(request, 0, YKV_HTTP_REQUEST_MAX);
    memset(response, 0, YKV_TTS_RESPONSE_MAX + 1U);
    free(request);
    free(response);
    free(decode);
    return playback.result;
}

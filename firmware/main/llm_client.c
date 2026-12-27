#include "llm_client.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "json_protocol.h"
#include "wav.h"
#if defined(ESP_PLATFORM)
#include "esp_timer.h"
#include "uart_bridge.h"
#endif

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_PART_BUFFER 2048U
#define HTTP_STATUS_ERROR (ESP_ERR_HTTP_BASE + 0x40)
#define TTS_STREAM_CHUNK 2048U
#define REQUEST_STREAM_STACK 256U
/* Stage-only diagnostics: piece numbers, byte counts and error names. Provider
 * bodies, URLs and header values are never logged. */
static const char *const TTS_TAG = "ykv-tts";
/* Speech providers can stall or return only a tail when given long input. The
 * panel therefore sends the input as sentence-sized requests and concatenates
 * their PCM behind one streaming WAV header. */
#define TTS_CHUNK_CHARS 180U
/* Pieces are cut at a sentence (>=90 chars), a word boundary (>=60) or the
 * 180-scalar piece window. There is no piece-count cap: the input itself is
 * bounded by the request/heap budget at call time. */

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
/* Grow the JSON/SSE staging buffer only as bytes actually arrive, so a short
 * answer (for example "Pong.") does not hold a 16 KiB block during TLS. */
static uint8_t *grown_buffer(uint8_t *buffer, size_t *capacity, size_t needed,
                             size_t maximum)
{
    if (needed <= *capacity) return buffer;
    if (needed > maximum) return NULL;
    size_t next = *capacity == 0U ? 1024U : *capacity;
    while (next < needed) {
        if (next > maximum / 2U) { next = maximum; break; }
        next *= 2U;
    }
    if (next > maximum) next = maximum;
    uint8_t *resized = (uint8_t *)realloc(buffer, next + 1U);
    if (resized == NULL) return NULL;
    *capacity = next;
    return resized;
}

static esp_err_t read_llm_answer(esp_http_client_handle_t client,
                                 char *answer, size_t answer_size,
                                 size_t response_max)
{
    const int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) return HTTP_STATUS_ERROR;
    uint8_t chunk[512];
    int mode = 0; /* 0 = deciding, 1 = JSON body, 2 = SSE */
    uint8_t *json = NULL;
    size_t json_used = 0U;
    size_t json_capacity = 0U;
    char *line = NULL;
    size_t line_used = 0U;
    size_t line_capacity = 0U;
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
                mode = c == '{' ? 1 : 2;
            } else if (mode == 1) {
                const size_t remaining = (size_t)got - offset;
                if (remaining > response_max - json_used) {
                    result = ESP_ERR_INVALID_SIZE;
                    break;
                }
                if (remaining != 0U) {
                    uint8_t *grown = grown_buffer(json, &json_capacity,
                                                  json_used + remaining,
                                                  response_max);
                    if (grown == NULL) { result = ESP_ERR_NO_MEM; break; }
                    json = grown;
                    memcpy(json + json_used, chunk + offset, remaining);
                    json_used += remaining;
                }
                offset = (size_t)got;
            } else {
                const unsigned char c = chunk[offset++];
                if (c == '\n') {
                    size_t line_length = line_used;
                    if (line_length > 0U && line[line_length - 1U] == '\r') {
                        --line_length;
                    }
                    /* A leading empty line means no event is pending. */
                    const ykv_llm_sse_line_status_t fed = line_length == 0U
                        ? YKV_LLM_SSE_IGNORE
                        : ykv_json_feed_llm_sse_line(line, line_length, answer,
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
                    if (line_used >= response_max) {
                        result = ESP_ERR_INVALID_SIZE;
                        break;
                    }
                    /* Grow the line buffer for the event line, not the 512 B
                     * socket read or the whole bounded response stream. */
                    const size_t needed = line_used + 1U;
                    if (needed > line_capacity) {
                        uint8_t *grown = grown_buffer((uint8_t *)line,
                                                      &line_capacity,
                                                      needed, response_max);
                        if (grown == NULL) { result = ESP_ERR_NO_MEM; break; }
                        line = (char *)grown;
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
                                                 answer, answer_size)) {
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
                           !ykv_json_llm_text_valid(answer)) {
                    result = HTTP_STATUS_ERROR;
                }
            }
        }
    }
    if (result != ESP_OK) answer[0] = '\0';
    if (line != NULL) {
        memset(line, 0, line_capacity + 1U);
        free(line);
    }
    if (json != NULL) {
        memset(json, 0, json_capacity + 1U);
        free(json);
    }
    return result;
}

typedef struct {
    esp_http_client_handle_t client;
    uint8_t buffer[REQUEST_STREAM_STACK];
    size_t used;
    bool ok;
} request_writer_stream_t;

static bool request_stream_sink(const void *data, size_t length, void *ctx)
{
    request_writer_stream_t *stream = (request_writer_stream_t *)ctx;
    if (stream == NULL || !stream->ok) return false;
    const uint8_t *source = (const uint8_t *)data;
    while (length > 0U) {
        const size_t space = sizeof(stream->buffer) - stream->used;
        const size_t take = length < space ? length : space;
        memcpy(stream->buffer + stream->used, source, take);
        stream->used += take;
        source += take;
        length -= take;
        if (stream->used == sizeof(stream->buffer)) {
            const esp_err_t written = write_all(stream->client,
                                                stream->buffer, stream->used);
            stream->used = 0U;
            if (written != ESP_OK) { stream->ok = false; return false; }
        }
    }
    return true;
}

static esp_err_t request_stream_finish(request_writer_stream_t *stream)
{
    if (!stream->ok) return ESP_ERR_HTTP_WRITE_DATA;
    if (stream->used == 0U) return ESP_OK;
    const esp_err_t written = write_all(stream->client, stream->buffer,
                                        stream->used);
    stream->used = 0U;
    if (written != ESP_OK) stream->ok = false;
    return written;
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
    /* Only one small multipart text buffer is needed at a time; the WAV is
     * written from the caller's resident product arena. */
    uint8_t *part = (uint8_t *)malloc(JSON_PART_BUFFER);
    if (part == NULL) return ESP_ERR_NO_MEM;
    size_t total = 0U;
    for (size_t i = 0; i < YKV_STT_MULTIPART_PARTS; ++i) {
        sizes[i] = i == 3U ? wav_length
            : ykv_json_append_stt_part(part, JSON_PART_BUFFER, i, NULL, 0U,
                                       config->stt.model_id, config->language);
        if (sizes[i] == 0U || total > INT32_MAX - sizes[i]) {
            free(part);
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
        if (i == 3U) {
            result = write_all(client, wav, sizes[i]);
        } else {
            if (ykv_json_append_stt_part(part, JSON_PART_BUFFER, i,
                                         NULL, 0U, config->stt.model_id,
                                         config->language) != sizes[i]) {
                result = ESP_ERR_INVALID_SIZE;
                break;
            }
            result = write_all(client, part, sizes[i]);
        }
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
    free(part);
    if (response != NULL) {
        memset(response, 0, YKV_HTTP_RESPONSE_MAX + 1U);
        free(response);
    }
    return result;
}

esp_err_t ykv_direct_chat(const ykv_app_config_t *config,
                          const char *system_prompt, const char *text,
                          char *answer, size_t answer_size)
{
    if (config == NULL || text == NULL || answer == NULL || answer_size < 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t request_size = ykv_json_llm_request_size(
        config->llm.model_id, system_prompt, text, NULL, 0U);
    if (request_size == 0U || request_size > (size_t)INT32_MAX) {
        answer[0] = '\0';
        return ESP_ERR_INVALID_ARG;
    }
    char *request = malloc(request_size);
    uint8_t *response = malloc(YKV_HTTP_RESPONSE_MAX + 1U);
    if (request == NULL || response == NULL) {
        free(request);
        free(response);
        answer[0] = '\0';
        return ESP_ERR_NO_MEM;
    }
    const size_t length = ykv_json_write_llm_request(config->llm.model_id,
                                                      system_prompt, text,
                                                      NULL, 0U,
                                                      request, request_size);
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
        (const char *)response, response_length, answer, answer_size)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) answer[0] = '\0';
    memset(request, 0, request_size);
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
    const size_t request_size = ykv_json_llm_request_size(
        config->model_id, ykv_llm_test_system_prompt(config), input,
        config->extras, config->extra_count);
    if (request_size == 0U || request_size > (size_t)INT32_MAX) {
        answer[0] = '\0';
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/chat/completions",
                                        "application/json", "application/json",
                                        &client);
    int status = 0;
    if (result == ESP_OK) {
        result = esp_http_client_open(client, (int)(request_size - 1U));
    }
    if (result == ESP_OK) {
        request_writer_stream_t *stream =
            (request_writer_stream_t *)calloc(1U, sizeof(*stream));
        if (stream == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            stream->client = client;
            stream->ok = true;
            const size_t length = ykv_json_stream_llm_request(
                config->model_id, ykv_llm_test_system_prompt(config), input,
                config->extras, config->extra_count,
                request_stream_sink, stream);
            const esp_err_t finished = request_stream_finish(stream);
            memset(stream->buffer, 0, sizeof(stream->buffer));
            free(stream);
            if (finished != ESP_OK) {
                result = finished;
            } else if (length == 0U) {
                result = ESP_ERR_INVALID_ARG;
            } else if (length != request_size - 1U) {
                result = ESP_ERR_HTTP_WRITE_DATA;
            }
        }
    }
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) {
        status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        result = read_llm_answer(client, answer, answer_size, YKV_HTTP_RESPONSE_MAX);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result != ESP_OK) answer[0] = '\0';
    return result;
}

/* The STT reply is a small {"text":"..."} object; the cap is shared with the
 * portal capture worker through llm_client.h. */

/* Exact multipart head size for parts 0..parts-3 (the file header part is
 * written separately or followed by the streaming WAV header). */
static size_t stt_head_size(const ykv_llm_test_config_t *config, size_t parts)
{
    if (parts < 3U) return 0U;
    size_t total = 0U;
    for (size_t i = 0U; i + 2U < parts; ++i) {
        const size_t n = ykv_json_stt_part_size_ex(
            i, config->model_id, config->language,
            config->extras, config->extra_count);
        if (n == 0U || total > SIZE_MAX - n) return 0U;
        total += n;
    }
    return total;
}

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
    const size_t extra_count = config->extra_count;
    const size_t parts = ykv_json_stt_part_count(extra_count);
    const size_t head_capacity = stt_head_size(config, parts);
    const size_t tail_capacity = ykv_json_stt_part_size_ex(
        parts != 0U ? parts - 1U : 0U, config->model_id, config->language,
        config->extras, extra_count);
    if (head_capacity == 0U || tail_capacity == 0U) return ESP_ERR_INVALID_SIZE;
    char *head = (char *)malloc(head_capacity);
    char *tail = (char *)malloc(tail_capacity);
    if (head == NULL || tail == NULL) {
        free(head);
        free(tail);
        return ESP_ERR_NO_MEM;
    }
    size_t head_length = 0U;
    size_t tail_length = 0U;
    bool head_ok = parts != 0U;
    for (size_t i = 0U; head_ok && i + 2U < parts; ++i) {
        const size_t n = ykv_json_append_stt_part_ex(
            head + head_length, head_capacity - head_length, i, NULL, 0U,
            config->model_id, config->language,
            config->extras, extra_count);
        if (n == 0U) { head_ok = false; break; }
        head_length += n;
    }
    if (head_ok) {
        tail_length = ykv_json_append_stt_part_ex(
            tail, tail_capacity, parts - 1U, NULL, 0U,
            config->model_id, config->language,
            config->extras, extra_count);
        head_ok = tail_length != 0U;
    }
    if (!head_ok ||
        wav_length > (size_t)INT32_MAX - head_length - tail_length) {
        free(head);
        free(tail);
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
    memset(head, 0, head_capacity);
    free(head);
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
    memset(tail, 0, tail_capacity);
    free(tail);
    return result;
}

#define YKV_STT_STREAM_CHUNK 4096U

/* One HTTP/1.1 chunk: hex length, payload, CRLF. esp_http_client_open(client,
 * -1) selects Transfer-Encoding: chunked but does not frame writes, so the
 * framing is emitted here. A 4 KiB PCM chunk is emitted as ONE contiguous
 * write (prefix+payload+CRLF) instead of three small writes: separate prefix
 * and CRLF writes interacted with Nagle/delayed-ACK and throttled the upload
 * below the 32 kB/s capture rate while the STT provider was reading. */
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

/* Coalesced streaming chunk writer. `buffer` must have 8 bytes of headroom
 * before the payload and 2 bytes after it; the caller fills buffer+8..+8+len.
 * The whole chunk is handed to esp_http_client_write() in one call. */
static esp_err_t write_stream_chunk(esp_http_client_handle_t client,
                                    uint8_t *buffer, size_t length)
{
    char prefix[16];
    const int n = snprintf(prefix, sizeof(prefix), "%x\r\n", (unsigned)length);
    if (n <= 0 || (size_t)n > 8U) return ESP_ERR_INVALID_SIZE;
    memcpy(buffer + 8U - (size_t)n, prefix, (size_t)n);
    buffer[8U + length] = '\r';
    buffer[9U + length] = '\n';
    return write_all(client, buffer + 8U - (size_t)n,
                     (size_t)n + length + 2U);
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
    const size_t extra_count = config->extra_count;
    const size_t parts = ykv_json_stt_part_count(extra_count);
    const size_t head_bytes = stt_head_size(config, parts);
    const size_t tail_capacity = ykv_json_stt_part_size_ex(
        parts != 0U ? parts - 1U : 0U, config->model_id, config->language,
        config->extras, extra_count);
    if (head_bytes == 0U || tail_capacity == 0U ||
        head_bytes > SIZE_MAX - YKV_WAV_HEADER_BYTES) return ESP_ERR_INVALID_SIZE;
    const size_t head_capacity = head_bytes + YKV_WAV_HEADER_BYTES;
    char *head = (char *)malloc(head_capacity);
    char *tail = (char *)malloc(tail_capacity);
    if (head == NULL || tail == NULL) {
        free(head);
        free(tail);
        return ESP_ERR_NO_MEM;
    }
    size_t head_length = 0U;
    bool head_ok = parts != 0U;
    for (size_t i = 0U; head_ok && i + 2U < parts; ++i) {
        const size_t n = ykv_json_append_stt_part_ex(
            head + head_length, head_capacity - head_length, i, NULL, 0U,
            config->model_id, config->language,
            config->extras, extra_count);
        if (n == 0U) { head_ok = false; break; }
        head_length += n;
    }
    /* The file part continues with the 44-byte WAV header; part 3 in the
     * buffered call carries the header and PCM together. */
    if (!head_ok || head_capacity - head_length < YKV_WAV_HEADER_BYTES) {
        free(head);
        free(tail);
        return ESP_ERR_INVALID_SIZE;
    }
    ykv_wav_write_streaming_header((uint8_t *)head + head_length);
    head_length += YKV_WAV_HEADER_BYTES;
    const size_t tail_length = ykv_json_append_stt_part_ex(
        tail, tail_capacity, parts - 1U, NULL, 0U,
        config->model_id, config->language, config->extras, extra_count);
    if (tail_length == 0U) {
        free(head);
        free(tail);
        return ESP_ERR_INVALID_SIZE;
    }
    char content_type[72];
    (void)snprintf(content_type, sizeof(content_type),
                   "multipart/form-data; boundary=%s",
                   ykv_stt_multipart_boundary);
#if defined(ESP_PLATFORM)
    const int64_t up_started_us = esp_timer_get_time();
    int64_t open_us = 0;
    int64_t write_us = 0;
    int64_t write_max_us = 0;
    int64_t read_us = 0;
    unsigned write_count = 0U;
#endif
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/audio/transcriptions",
                                        content_type, "application/json",
                                        &client);
    if (result == ESP_OK) result = esp_http_client_open(client, -1);
    if (result == ESP_OK) {
        result = write_chunk(client, (const uint8_t *)head, head_length);
    }
#if defined(ESP_PLATFORM)
    open_us = esp_timer_get_time() - up_started_us;
#endif
    memset(head, 0, head_capacity);
    free(head);
    uint8_t *buffer = NULL;
    size_t pcm_bytes = 0U;
    if (result == ESP_OK) {
        buffer = (uint8_t *)malloc(YKV_STT_STREAM_CHUNK + 16U);
        if (buffer == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            bool eof = false;
            while (!eof && result == ESP_OK) {
                size_t filled = 0U;
                while (filled < YKV_STT_STREAM_CHUNK) {
                    size_t received = 0U;
#if defined(ESP_PLATFORM)
                    const int64_t read_started = esp_timer_get_time();
#endif
                    const bool more = read_pcm(read_ctx,
                                               buffer + 8U + filled,
                                               YKV_STT_STREAM_CHUNK - filled,
                                               &received);
#if defined(ESP_PLATFORM)
                    read_us += esp_timer_get_time() - read_started;
#endif
                    if (!more) {
                        eof = true;
                        break;
                    }
                    if (received == 0U) {
                        eof = true;
                        break;
                    }
                    if (received > YKV_STT_STREAM_CHUNK - filled ||
                        pcm_bytes > YKV_STT_TEST_MAX_WAV_BYTES -
                                         YKV_WAV_HEADER_BYTES -
                                         filled - received) {
                        result = ESP_ERR_INVALID_SIZE;
                        break;
                    }
                    filled += received;
                }
                if (result != ESP_OK) break;
                if (filled != 0U) {
#if defined(ESP_PLATFORM)
                    const int64_t write_started = esp_timer_get_time();
#endif
                    result = write_stream_chunk(client, buffer, filled);
#if defined(ESP_PLATFORM)
                    const int64_t write_elapsed = esp_timer_get_time() - write_started;
                    write_us += write_elapsed;
                    if (write_elapsed > write_max_us) write_max_us = write_elapsed;
                    ++write_count;
#endif
                    if (result != ESP_OK) break;
                    pcm_bytes += filled;
                }
            }
        }
    }
#if defined(ESP_PLATFORM)
    uart_bridge_logf("STT-UP: bytes=%u writes=%u open_ms=%u write_ms=%u "
                     "write_max_ms=%u read_ms=%u total_ms=%u",
                     (unsigned)pcm_bytes, write_count,
                     (unsigned)(open_us / 1000),
                     (unsigned)(write_us / 1000),
                     (unsigned)(write_max_us / 1000),
                     (unsigned)(read_us / 1000),
                     (unsigned)((esp_timer_get_time() - up_started_us) / 1000));
#endif
    if (buffer != NULL) {
        memset(buffer, 0, YKV_STT_STREAM_CHUNK + 16U);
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
    memset(tail, 0, tail_capacity);
    free(tail);
    return result;
}

static size_t utf8_char_size(const unsigned char *text, size_t remaining)
{
    if (remaining == 0U) return 0U;
    const unsigned char first = text[0];
    if (first < 0x80U) return 1U;
    if (first >= 0xc2U && first <= 0xdfU) return remaining >= 2U ? 2U : 0U;
    if (first >= 0xe0U && first <= 0xefU) return remaining >= 3U ? 3U : 0U;
    if (first >= 0xf0U && first <= 0xf4U) return remaining >= 4U ? 4U : 0U;
    return 0U;
}

/* Next TTS request token window: at most max_chars scalars, cut after sentence
 * punctuation or a word boundary when one is available, never inside a UTF-8
 * character. */
static size_t tts_next_chunk(const char *text, size_t remaining,
                             size_t max_chars)
{
    const unsigned char *source = (const unsigned char *)text;
    size_t index = 0U;
    size_t scalars = 0U;
    size_t sentence = 0U;
    size_t space = 0U;
    while (index < remaining && scalars < max_chars) {
        size_t size = utf8_char_size(source + index, remaining - index);
        if (size == 0U) size = 1U;
        const unsigned char cp = source[index];
        index += size;
        ++scalars;
        const bool at_end = index >= remaining;
        const bool followed_by_space = !at_end &&
            (source[index] == ' ' || source[index] == '\t');
        if (cp == ' ' || cp == '\t') {
            space = index;
        } else if ((cp == '.' || cp == '!' || cp == '?' || cp == ';' ||
                    cp == ':') && (at_end || followed_by_space)) {
            sentence = index;
        }
    }
    if (index >= remaining) return index;
    if (sentence >= max_chars / 2U) return sentence;
    if (space >= max_chars / 3U) return space;
    return index;
}

static esp_err_t read_exact_http(esp_http_client_handle_t client,
                                 uint8_t *buffer, size_t length)
{
    size_t used = 0U;
    while (used < length) {
        const int got = esp_http_client_read(client, (char *)(buffer + used),
                                            (int)(length - used));
        if (got <= 0) return ESP_FAIL;
        used += (size_t)got;
    }
    return ESP_OK;
}

static uint32_t read_le32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8U) |
           ((uint32_t)data[2] << 16U) | ((uint32_t)data[3] << 24U);
}

/* Walk the RIFF/WAVE chunks of one provider answer and stop at the PCM data.
 * fmt is copied so the first answer can supply the streaming header. */
static esp_err_t tts_read_wav_head(esp_http_client_handle_t client,
                                   uint8_t fmt[16], bool *has_format,
                                   uint32_t *data_length)
{
    *has_format = false;
    *data_length = 0U;
    uint8_t head[12];
    if (read_exact_http(client, head, sizeof(head)) != ESP_OK) return ESP_FAIL;
    if (memcmp(head, "RIFF", 4U) != 0 || memcmp(head + 8U, "WAVE", 4U) != 0) {
        return ESP_FAIL;
    }
    for (unsigned chunks = 0U; chunks < 16U; ++chunks) {
        uint8_t chunk[8];
        if (read_exact_http(client, chunk, sizeof(chunk)) != ESP_OK) {
            return ESP_FAIL;
        }
        const uint32_t size = read_le32(chunk + 4U);
        const bool padded = (size & 1U) != 0U;
        if (memcmp(chunk, "fmt ", 4U) == 0) {
            if (size < 16U || size > 40U) return ESP_FAIL;
            uint8_t body[40];
            if (read_exact_http(client, body, size) != ESP_OK) return ESP_FAIL;
            memcpy(fmt, body, 16U);
            *has_format = true;
            if (padded) {
                uint8_t pad = 0U;
                if (read_exact_http(client, &pad, 1U) != ESP_OK) return ESP_FAIL;
            }
            continue;
        }
        if (memcmp(chunk, "data", 4U) == 0) {
            *data_length = size;
            return ESP_OK;
        }
        if (size > 65536U) return ESP_FAIL;
        uint8_t skip[32];
        uint32_t left = size;
        while (left > 0U) {
            const size_t take = left < sizeof(skip) ? left : sizeof(skip);
            if (read_exact_http(client, skip, take) != ESP_OK) return ESP_FAIL;
            left -= (uint32_t)take;
        }
        if (padded) {
            uint8_t pad = 0U;
            if (read_exact_http(client, &pad, 1U) != ESP_OK) return ESP_FAIL;
        }
    }
    return ESP_FAIL;
}

/* One streaming WAV header for PCM concatenated from several provider answers.
 * The sizes use the conventional unknown-length marker; the browser reads to
 * the end of the chunked response. */
static void tts_write_stream_header(uint8_t out[44], const uint8_t fmt[16])
{
    memcpy(out, "RIFF", 4U);
    out[4] = 0xffU;
    out[5] = 0xffU;
    out[6] = 0xffU;
    out[7] = 0xffU;
    memcpy(out + 8U, "WAVE", 4U);
    memcpy(out + 12U, "fmt ", 4U);
    out[16] = 16U;
    out[17] = 0U;
    out[18] = 0U;
    out[19] = 0U;
    memcpy(out + 20U, fmt, 16U);
    memcpy(out + 36U, "data", 4U);
    out[40] = 0xffU;
    out[41] = 0xffU;
    out[42] = 0xffU;
    out[43] = 0xffU;
}

static esp_err_t tts_forward_data(esp_http_client_handle_t client,
                                  uint32_t data_length, uint8_t *buffer,
                                  size_t capacity,
                                  esp_err_t (*write)(void *ctx,
                                                     const uint8_t *data,
                                                     size_t length),
                                  void *ctx, size_t *forwarded)
{
    const bool unknown = data_length == 0xffffffffU;
    uint32_t left = data_length;
    while (unknown || left > 0U) {
        size_t want = capacity;
        if (!unknown && left < want) want = left;
        const int got = esp_http_client_read(client, (char *)buffer, (int)want);
        if (got < 0) return ESP_FAIL;
        if (got == 0) return unknown ? ESP_OK : ESP_FAIL;
        const esp_err_t result = write(ctx, buffer, (size_t)got);
        if (result != ESP_OK) return result;
        *forwarded += (size_t)got;
        if (!unknown) left -= (uint32_t)got;
    }
    return ESP_OK;
}

typedef struct {
    esp_err_t (*start)(void *ctx);
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length);
    void *ctx;
    uint8_t format[16];
    bool have_format;
    bool started;
    bool failed;
} tts_stream_t;

/* Ask the provider for one sentence-sized piece and forward its PCM. The
 * streaming HTTP response (and its single WAV header) is started once, right
 * before the first PCM bytes, so failures of the first piece can still be
 * reported as JSON and later pieces are appended to the same stream. */
static esp_err_t tts_stream_piece(const ykv_llm_test_config_t *config,
                                  const char *piece, size_t request_size,
                                  uint8_t *buffer, tts_stream_t *stream,
                                  size_t *piece_forwarded, int *status_out)
{
    *piece_forwarded = 0U;
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/audio/speech",
                                        "application/json", "audio/wav",
                                        &client);
    if (result == ESP_OK) {
        result = esp_http_client_open(client, (int)(request_size - 1U));
    }
    if (result == ESP_OK) {
        request_writer_stream_t *writer =
            (request_writer_stream_t *)calloc(1U, sizeof(*writer));
        if (writer == NULL) {
            result = ESP_ERR_NO_MEM;
        } else {
            writer->client = client;
            writer->ok = true;
            const size_t length = ykv_json_stream_tts_request(
                config->model_id, config->voice_id, piece, 100U,
                config->extras, config->extra_count,
                request_stream_sink, writer);
            const esp_err_t finished = request_stream_finish(writer);
            memset(writer->buffer, 0, sizeof(writer->buffer));
            free(writer);
            if (finished != ESP_OK) {
                result = finished;
            } else if (length == 0U) {
                result = ESP_ERR_INVALID_ARG;
            } else if (length != request_size - 1U) {
                result = ESP_ERR_HTTP_WRITE_DATA;
            }
        }
    }
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0) {
        result = ESP_ERR_HTTP_FETCH_HEADER;
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    uint32_t data_length = 0U;
    bool has_format = false;
    uint8_t chunk_format[16];
    if (result == ESP_OK) {
        result = tts_read_wav_head(client, chunk_format, &has_format,
                                   &data_length);
        if (result == ESP_OK && has_format) {
            memcpy(stream->format, chunk_format, sizeof(stream->format));
            stream->have_format = true;
        }
    }
    if (result == ESP_OK && !stream->started) {
        if (!stream->have_format) {
            result = HTTP_STATUS_ERROR;
        } else {
            result = stream->start(stream->ctx);
            if (result == ESP_OK) {
                uint8_t header[44];
                tts_write_stream_header(header, stream->format);
                result = stream->write(stream->ctx, header, sizeof(header));
            }
            if (result == ESP_OK) {
                stream->started = true;
            } else {
                stream->failed = true;
            }
        }
    }
    if (result == ESP_OK) {
        result = tts_forward_data(client, data_length, buffer,
                                  TTS_STREAM_CHUNK, stream->write, stream->ctx,
                                  piece_forwarded);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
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
    uint8_t *buffer = (uint8_t *)malloc(TTS_STREAM_CHUNK);
    if (buffer == NULL) return ESP_ERR_NO_MEM;
    /* The provider is asked one sentence-sized piece at a time with the raw
     * text unchanged; a single long request can make a provider return only
     * the tail of the audio. There is no character-count cap here. */
    const size_t source_length = strlen(input);
    tts_stream_t stream;
    memset(&stream, 0, sizeof(stream));
    stream.start = start;
    stream.write = write;
    stream.ctx = ctx;
    size_t forwarded = 0U;
    size_t offset = 0U;
    unsigned chunks = 0U;
    esp_err_t result = ESP_OK;
    while (offset < source_length && result == ESP_OK) {
        ++chunks;
        while (offset < source_length &&
               (input[offset] == ' ' || input[offset] == '\t' ||
                input[offset] == '\r' || input[offset] == '\n')) {
            ++offset;
        }
        if (offset >= source_length) break;
        size_t chunk_length = tts_next_chunk(input + offset,
                                            source_length - offset,
                                            TTS_CHUNK_CHARS);
        while (chunk_length > 0U &&
               (input[offset + chunk_length - 1U] == ' ' ||
                input[offset + chunk_length - 1U] == '\t' ||
                input[offset + chunk_length - 1U] == '\r' ||
                input[offset + chunk_length - 1U] == '\n')) {
            --chunk_length;
        }
        if (chunk_length == 0U) {
            ++offset;
            continue;
        }
        const size_t piece_size = chunk_length + 1U;
        char *piece = (char *)malloc(piece_size);
        if (piece == NULL) {
            result = ESP_ERR_NO_MEM;
            break;
        }
        memcpy(piece, input + offset, chunk_length);
        piece[chunk_length] = '\0';
        const size_t request_size = ykv_json_tts_request_size(
            config->model_id, config->voice_id, piece, 100U,
            config->extras, config->extra_count);
        /* A piece is retried once when nothing of it has been forwarded yet:
         * Wi-Fi and provider connections on this LAN fail intermittently, and
         * starting over is only safe before the first PCM byte of the piece. */
        size_t piece_forwarded = 0U;
        for (unsigned attempt = 1U; attempt <= 2U; ++attempt) {
            if (request_size == 0U || request_size > (size_t)INT32_MAX) {
                result = ESP_ERR_INVALID_ARG;
                break;
            }
            result = tts_stream_piece(config, piece, request_size, buffer,
                                      &stream, &piece_forwarded, status_out);
            if (result == ESP_OK) break;
            ESP_LOGW(TTS_TAG,
                     "piece=%u attempt=%u status=%d err=%s forwarded=%u",
                     chunks, attempt, status_out != NULL ? *status_out : 0,
                     esp_err_to_name(result), (unsigned)piece_forwarded);
            if (piece_forwarded != 0U || stream.failed) break;
        }
        memset(piece, 0, piece_size);
        free(piece);
        forwarded += piece_forwarded;
        /* The first piece chooses the WAV format and starts the response: if it
         * cannot be forwarded the request has produced neither audio nor a
         * valid stream, so it is reported as a failure instead of an empty
         * WAV. Later failures keep the already-started audio. */
        if (result != ESP_OK && !stream.started) break;
        if (result == ESP_OK) {
            offset += chunk_length;
        } else if (forwarded > 0U) {
            break;
        }
    }
    free(buffer);
    if (result == ESP_OK && (!stream.started || forwarded == 0U)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) {
        ESP_LOGW(TTS_TAG, "stream failed after %u bytes (%u pieces): %s",
                 (unsigned)forwarded, chunks, esp_err_to_name(result));
    }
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
    char *request = NULL;
    size_t request_size = 0U;
    uint8_t *response = malloc(YKV_TTS_RESPONSE_MAX + 1U);
    uint8_t *decode = malloc(YKV_TTS_DECODE_BUFFER_BYTES);
    if (response == NULL || decode == NULL) {
        free(response);
        free(decode);
        (void)finish_playback(ctx);
        return ESP_ERR_NO_MEM;
    }
    request_size = ykv_json_tts_request_size(
        config->tts.model_id, config->voice_id, answer, config->tts_speed_x100,
        NULL, 0U);
    size_t request_length = 0U;
    if (request_size != 0U && request_size <= (size_t)INT32_MAX) {
        request = (char *)malloc(request_size);
        if (request != NULL) {
            request_length = ykv_json_write_tts_request(
                config->tts.model_id, config->voice_id, answer,
                config->tts_speed_x100, NULL, 0U, request, request_size);
        }
    }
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
    if (request != NULL) {
        memset(request, 0, request_size);
        free(request);
    }
    memset(response, 0, YKV_TTS_RESPONSE_MAX + 1U);
    free(response);
    free(decode);
    return playback.result;
}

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
static bool (*s_abort_check)(void);

void ykv_http_set_abort_check(bool (*check)(void))
{
    s_abort_check = check;
}

static bool http_aborted(void)
{
    return s_abort_check != NULL && s_abort_check();
}

/* TTS provider receive telemetry: measures ONLY the time blocked inside the
 * http read for the provider response (never playback/sink back-pressure).
 * It separates a slow Wi-Fi/provider download from local decode/playback
 * stalls. Values stay in microseconds; the log prints milliseconds. */
#if defined(ESP_PLATFORM)
#define TTS_RX_NOW() esp_timer_get_time()
#else
#define TTS_RX_NOW() 0LL
#endif

typedef struct {
    int64_t started_us;
    int64_t open_us;
    int64_t headers_us;
    int64_t first_payload_us;
    int64_t read_us;
    int64_t read_max_us;
    int64_t stall_us;
    unsigned reads;
    unsigned stalls;
    size_t bytes;
    bool first_seen;
} tts_rx_stats_t;

static void tts_rx_begin(tts_rx_stats_t *stats)
{
    memset(stats, 0, sizeof(*stats));
    stats->started_us = TTS_RX_NOW();
}

static int tts_rx_read(esp_http_client_handle_t client, char *buffer,
                       int length, tts_rx_stats_t *stats)
{
    const int64_t began = TTS_RX_NOW();
    const int got = esp_http_client_read(client, buffer, length);
    const int64_t elapsed = TTS_RX_NOW() - began;
    if (stats != NULL) {
        ++stats->reads;
        stats->read_us += elapsed;
        if (elapsed > stats->read_max_us) stats->read_max_us = elapsed;
        if (elapsed >= 500000LL) {
            ++stats->stalls;
            stats->stall_us += elapsed;
        }
        if (got > 0) {
            stats->bytes += (size_t)got;
            if (!stats->first_seen) {
                stats->first_seen = true;
                stats->first_payload_us = TTS_RX_NOW() - stats->started_us;
            }
        }
    }
    return got;
}

static void tts_rx_log(const char *mode, const tts_rx_stats_t *stats,
                       int status, esp_err_t result)
{
#if defined(ESP_PLATFORM)
    if (stats == NULL) return;
    const int64_t total = TTS_RX_NOW() - stats->started_us;
    uart_bridge_logf(
        "TTS-RX: mode=%s bytes_in=%u reads=%u read_ms=%ld read_max_ms=%ld "
        "stalls=%u stall_ms=%ld open_ms=%ld headers_ms=%ld first_ms=%ld "
        "total_ms=%ld status=%d err=%s",
        mode != NULL ? mode : "?",
        (unsigned)stats->bytes, stats->reads,
        (long)(stats->read_us / 1000),
        (long)(stats->read_max_us / 1000),
        stats->stalls,
        (long)(stats->stall_us / 1000),
        (long)(stats->open_us / 1000),
        (long)(stats->headers_us / 1000),
        (long)(stats->first_payload_us / 1000),
        (long)(total / 1000), status, esp_err_to_name(result));
#else
    (void)mode; (void)stats; (void)status; (void)result;
#endif
}
/* The speech provider is asked for the whole answer in ONE OpenAI-compatible
 * streaming request: response_format:"pcm" + stream:true. Splitting an answer
 * into sentence pieces made every piece a separate HTTP request; each boundary
 * added the provider's time-to-first-byte and the playback ring drained before
 * the next piece arrived, audibly stuttering long answers. The provider still
 * chunks the stream by sentence internally (X-Stream-Mode: sentence-chunked),
 * so the first PCM bytes now arrive in ~0.1-0.4 s instead of after the whole
 * WAV was synthesized. The input is still bounded only by the request/heap
 * budget at call time and is never rewritten on-device. */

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

static esp_err_t read_llm_answer_cb(esp_http_client_handle_t client,
                                    char *answer, size_t answer_size,
                                    size_t response_max,
                                    ykv_text_delta_fn on_delta, void *ctx)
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
        if (http_aborted()) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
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
                        : ykv_json_feed_llm_sse_delta_line(
                              line, line_length, answer, answer_size,
                              &answer_used, on_delta, ctx);
                    line_used = 0U;
                    if (fed == YKV_LLM_SSE_INVALID || fed == YKV_LLM_SSE_ABORT) {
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
                const ykv_llm_sse_line_status_t fed_tail =
                    ykv_json_feed_llm_sse_delta_line(
                        line, line_length, answer, answer_size, &answer_used,
                        on_delta, ctx);
                if (fed_tail == YKV_LLM_SSE_INVALID ||
                    fed_tail == YKV_LLM_SSE_ABORT) {
                    result = HTTP_STATUS_ERROR;
                }
            }
            if (result == ESP_OK) {
                if (!sse_done && !esp_http_client_is_complete_data_received(client)) {
                    result = ESP_FAIL;
                } else {
                    ykv_json_trim_stream_trailing_space(answer, &answer_used);
                    if (answer_used == 0U || !ykv_json_llm_text_valid(answer)) {
                        result = HTTP_STATUS_ERROR;
                    }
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

/* Incremental STT response reader: OpenAI-compatible text/event-stream
 * (`transcript.text.delta` / `transcript.text.done` / `[DONE]`) or the bounded
 * `{"text":"..."}` JSON object. The first delta is reported through on_delta
 * before the stream ends. */
static esp_err_t read_stt_response(esp_http_client_handle_t client,
                                   char *text, size_t text_size,
                                   ykv_text_delta_fn on_delta, void *ctx)
{
    const int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) return HTTP_STATUS_ERROR;
    uint8_t chunk[512];
    int mode = 0; /* 0 deciding, 1 JSON body, 2 SSE */
    uint8_t *json = NULL;
    size_t json_used = 0U;
    size_t json_capacity = 0U;
    char *line = NULL;
    size_t line_used = 0U;
    size_t line_capacity = 0U;
    size_t text_used = 0U;
    bool sse_done = false;
    esp_err_t result = ESP_OK;
    text[0] = '\0';
    for (;;) {
        if (http_aborted()) { result = ESP_ERR_INVALID_STATE; break; }
        const int got = esp_http_client_read(client, (char *)chunk, (int)sizeof(chunk));
        if (got < 0) { result = ESP_FAIL; break; }
        if (got == 0) break;
        size_t offset = 0U;
        while (offset < (size_t)got && result == ESP_OK && !sse_done) {
            if (mode == 0) {
                const unsigned char c = chunk[offset];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++offset; continue; }
                mode = c == '{' ? 1 : 2;
            } else if (mode == 1) {
                const size_t remaining = (size_t)got - offset;
                if (remaining > YKV_STT_RESPONSE_MAX - json_used) {
                    result = ESP_ERR_INVALID_SIZE; break;
                }
                if (remaining != 0U) {
                    uint8_t *grown = grown_buffer(json, &json_capacity,
                                                  json_used + remaining,
                                                  YKV_STT_RESPONSE_MAX);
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
                    if (line_length > 0U && line[line_length - 1U] == '\r') --line_length;
                    line_used = 0U;
                    if (line_length == 0U) continue;
                    const ykv_llm_sse_line_status_t fed = ykv_json_feed_stt_sse_line(
                        line, line_length, text, text_size, &text_used,
                        on_delta, ctx);
                    if (fed == YKV_LLM_SSE_INVALID || fed == YKV_LLM_SSE_ABORT) {
                        result = HTTP_STATUS_ERROR; break;
                    }
                    if (fed == YKV_LLM_SSE_DONE) { sse_done = true; break; }
                } else {
                    const size_t needed = line_used + 1U;
                    if (needed > YKV_STT_RESPONSE_MAX) {
                        result = ESP_ERR_INVALID_SIZE; break;
                    }
                    if (needed > line_capacity) {
                        uint8_t *grown = grown_buffer((uint8_t *)line, &line_capacity,
                                                      needed, YKV_STT_RESPONSE_MAX);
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
        if (mode == 1) {
            if (!esp_http_client_is_complete_data_received(client)) result = ESP_FAIL;
            else {
                json[json_used] = 0U;
                if (!ykv_json_extract_stt_text((const char *)json, json_used,
                                               text, text_size)) result = HTTP_STATUS_ERROR;
                else if (on_delta != NULL && text[0] != '\0') {
                    if (!on_delta(text, strlen(text), ctx)) result = ESP_FAIL;
                }
            }
        } else if (mode == 2) {
            if (!sse_done && line_used > 0U) {
                size_t line_length = line_used;
                if (line[line_length - 1U] == '\r') --line_length;
                if (line_length > 0U) {
                    const ykv_llm_sse_line_status_t fed = ykv_json_feed_stt_sse_line(
                        line, line_length, text, text_size, &text_used,
                        on_delta, ctx);
                    if (fed == YKV_LLM_SSE_INVALID || fed == YKV_LLM_SSE_ABORT) {
                        result = HTTP_STATUS_ERROR;
                    } else if (fed == YKV_LLM_SSE_DONE) {
                        sse_done = true;
                    }
                }
            }
            if (result == ESP_OK) {
                if (!sse_done && !esp_http_client_is_complete_data_received(client)) {
                    result = ESP_FAIL;
                } else if (!ykv_json_stt_finish_stream(text, text_size,
                                                       &text_used)) {
                    result = HTTP_STATUS_ERROR;
                }
            }
        } else {
            result = ESP_FAIL;
        }
    }
    if (result != ESP_OK) text[0] = '\0';
    if (line != NULL) { memset(line, 0, line_capacity + 1U); free(line); }
    if (json != NULL) { memset(json, 0, json_capacity + 1U); free(json); }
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
                                size_t max_wav_bytes,
                                char *text, size_t text_size)
{
    if (config == NULL || wav == NULL || max_wav_bytes < YKV_WAV_HEADER_BYTES ||
        wav_length > max_wav_bytes || text == NULL || text_size < 2U) {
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
                                   "/audio/transcriptions", content_type,
                                   "text/event-stream, application/json");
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
                    "/chat/completions", "application/json",
                    "text/event-stream, application/json");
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

static esp_err_t llm_test_chat_cb(const ykv_llm_test_config_t *config,
                                  bool allow_insecure_http, const char *input,
                                  char *answer, size_t answer_size,
                                  int *status_out,
                                  ykv_text_delta_fn on_delta, void *delta_ctx)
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
                                        "application/json",
                                        "text/event-stream, application/json",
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
        result = read_llm_answer_cb(client, answer, answer_size, YKV_HTTP_RESPONSE_MAX,
                                    on_delta, delta_ctx);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result != ESP_OK) answer[0] = '\0';
    return result;
}

esp_err_t ykv_llm_test_chat(const ykv_llm_test_config_t *config,
                            bool allow_insecure_http, const char *input,
                            char *answer, size_t answer_size, int *status_out)
{
    return llm_test_chat_cb(config, allow_insecure_http, input, answer,
                            answer_size, status_out, NULL, NULL);
}

esp_err_t ykv_llm_test_chat_ex(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http, const char *input,
                               char *answer, size_t answer_size, int *status_out,
                               ykv_text_delta_fn on_delta, void *delta_ctx)
{
    return llm_test_chat_cb(config, allow_insecure_http, input, answer,
                            answer_size, status_out, on_delta, delta_ctx);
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

static esp_err_t stt_test_transcribe_cb(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes, size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    ykv_text_delta_fn on_delta, void *delta_ctx)
{
    if (status_out != NULL) *status_out = 0;
    if (text != NULL && text_size > 0U) text[0] = '\0';
    if (config == NULL || read_audio == NULL || text == NULL || text_size < 2U ||
        max_wav_bytes < 44U || wav_length < 44U ||
        wav_length > max_wav_bytes ||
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
                                        content_type,
                                        "text/event-stream, application/json",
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
        result = read_stt_response(client, text, text_size, on_delta, delta_ctx);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result != ESP_OK) text[0] = '\0';
    (void)response;
    (void)response_length;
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
static esp_err_t stt_test_transcribe_stream_cb(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out, ykv_text_delta_fn on_delta, void *delta_ctx)
{
    if (status_out != NULL) *status_out = 0;
    if (pcm_bytes_out != NULL) *pcm_bytes_out = 0U;
    if (text != NULL && text_size > 0U) text[0] = '\0';
    if (config == NULL || read_pcm == NULL || text == NULL || text_size < 2U ||
        max_wav_bytes < YKV_WAV_HEADER_BYTES ||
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
                                        content_type,
                                        "text/event-stream, application/json",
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
                        pcm_bytes > max_wav_bytes - YKV_WAV_HEADER_BYTES -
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
        result = read_stt_response(client, text, text_size, on_delta, delta_ctx);
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (pcm_bytes_out != NULL) *pcm_bytes_out = pcm_bytes;
    if (result != ESP_OK) text[0] = '\0';
    (void)response;
    (void)response_length;
    memset(tail, 0, tail_capacity);
    free(tail);
    return result;
}

esp_err_t ykv_stt_test_transcribe(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes, size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out)
{
    return stt_test_transcribe_cb(config, allow_insecure_http, max_wav_bytes,
                                  wav_length, read_audio, read_ctx, text,
                                  text_size, status_out, NULL, NULL);
}

esp_err_t ykv_stt_test_transcribe_ex(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes, size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    ykv_text_delta_fn on_delta, void *delta_ctx)
{
    return stt_test_transcribe_cb(config, allow_insecure_http, max_wav_bytes,
                                  wav_length, read_audio, read_ctx, text,
                                  text_size, status_out, on_delta, delta_ctx);
}

esp_err_t ykv_stt_test_transcribe_stream(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out)
{
    return stt_test_transcribe_stream_cb(config, allow_insecure_http,
                                         max_wav_bytes, read_pcm,
                                         read_ctx, text, text_size, status_out,
                                         pcm_bytes_out, NULL, NULL);
}

esp_err_t ykv_stt_test_transcribe_stream_ex(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out, ykv_text_delta_fn on_delta, void *delta_ctx)
{
    return stt_test_transcribe_stream_cb(config, allow_insecure_http,
                                         max_wav_bytes, read_pcm,
                                         read_ctx, text, text_size, status_out,
                                         pcm_bytes_out, on_delta, delta_ctx);
}

/* STT stream request: multipart upload with the saved STT endpoint. The
 * response is consumed incrementally (SSE transcript deltas preferred, JSON
 * fallback) and each delta is reported through on_delta. The upload itself is
 * completed before headers arrive, so the first STT delta is the earliest
 * signal that the transcript (and thus the LLM request) exists. */
struct ykv_stt_stream_s {
    const ykv_llm_test_config_t *config;
    bool allow_insecure;
    int *status_out;
};

ykv_stt_stream_request_t *ykv_stt_stream_begin(
    const ykv_llm_test_config_t *config, int *status_out)
{
    if (status_out != NULL) *status_out = 0;
    if (config == NULL) return NULL;
    ykv_stt_stream_request_t *stream =
        (ykv_stt_stream_request_t *)calloc(1U, sizeof(*stream));
    if (stream == NULL) return NULL;
    stream->config = config;
    stream->allow_insecure = true;
    stream->status_out = status_out;
    return stream;
}

void ykv_stt_stream_free(ykv_stt_stream_request_t *stream)
{
    if (stream == NULL) return;
    memset(stream, 0, sizeof(*stream));
    free(stream);
}

esp_err_t ykv_stt_stream_run(
    ykv_stt_stream_request_t *stream, const char *wav_bytes, size_t wav_length,
    char *text, size_t text_size, ykv_text_delta_fn on_delta, void *ctx)
{
    if (stream == NULL || wav_bytes == NULL || text == NULL || text_size < 2U)
        return ESP_ERR_INVALID_ARG;
    const ykv_llm_test_config_t *config = stream->config;
    const size_t extra_count = config->extra_count;
    const size_t parts = ykv_json_stt_part_count(extra_count);
    const size_t file_index = 3U + extra_count;
    if (parts == 0U || file_index >= parts) return ESP_ERR_INVALID_SIZE;
    const size_t head_capacity = stt_head_size(config, parts);
    const size_t tail_capacity = ykv_json_stt_part_size_ex(
        parts - 1U, config->model_id, config->language,
        config->extras, extra_count);
    if (head_capacity == 0U || tail_capacity == 0U ||
        wav_length > (size_t)INT32_MAX - head_capacity - tail_capacity)
        return ESP_ERR_INVALID_SIZE;
    char *head = (char *)malloc(head_capacity);
    char *tail = (char *)malloc(tail_capacity);
    if (head == NULL || tail == NULL) { free(head); free(tail); return ESP_ERR_NO_MEM; }
    size_t head_length = 0U;
    bool ok = true;
    for (size_t i = 0U; ok && i + 2U < parts; ++i) {
        const size_t n = ykv_json_append_stt_part_ex(
            head + head_length, head_capacity - head_length, i, NULL, 0U,
            config->model_id, config->language, config->extras, extra_count);
        if (n == 0U) { ok = false; break; }
        head_length += n;
    }
    const size_t tail_length = ykv_json_append_stt_part_ex(
        tail, tail_capacity, parts - 1U, NULL, 0U, config->model_id,
        config->language, config->extras, extra_count);
    if (!ok || tail_length == 0U) {
        memset(head, 0, head_capacity); free(head);
        memset(tail, 0, tail_capacity); free(tail);
        return ESP_ERR_INVALID_SIZE;
    }
    char content_type[72];
    (void)snprintf(content_type, sizeof(content_type),
                   "multipart/form-data; boundary=%s", ykv_stt_multipart_boundary);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/audio/transcriptions",
                                        content_type,
                                        "text/event-stream, application/json",
                                        &client);
    const size_t total = head_length + wav_length + tail_length;
    if (result == ESP_OK) result = esp_http_client_open(client, (int)total);
    if (result == ESP_OK) result = write_all(client, (const uint8_t *)head, head_length);
    if (result == ESP_OK) result = write_all(client, (const uint8_t *)wav_bytes, wav_length);
    if (result == ESP_OK) result = write_all(client, (const uint8_t *)tail, tail_length);
    memset(head, 0, head_capacity); free(head);
    memset(tail, 0, tail_capacity); free(tail);
    if (result == ESP_OK && esp_http_client_fetch_headers(client) < 0)
        result = ESP_ERR_HTTP_FETCH_HEADER;
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (stream->status_out != NULL) *stream->status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK)
        result = read_stt_response(client, text, text_size, on_delta, ctx);
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    if (result != ESP_OK) text[0] = '\0';
    return result;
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

typedef struct {
    esp_http_client_handle_t client;
    const uint8_t *prefix;
    size_t prefix_length;
    size_t prefix_position;
} tts_reader_t;

static esp_err_t tts_reader_read(tts_reader_t *reader, uint8_t *buffer,
                                 size_t length)
{
    size_t used = 0U;
    while (used < length) {
        if (reader->prefix_position < reader->prefix_length) {
            const size_t available = reader->prefix_length -
                                     reader->prefix_position;
            size_t take = length - used;
            if (take > available) take = available;
            memcpy(buffer + used, reader->prefix + reader->prefix_position,
                   take);
            reader->prefix_position += take;
            used += take;
        } else {
            const size_t remaining = length - used;
            const int got = esp_http_client_read(
                reader->client, (char *)(buffer + used), (int)remaining);
            if (got <= 0) return ESP_FAIL;
            used += (size_t)got;
        }
    }
    return ESP_OK;
}

/* Walk the RIFF/WAVE chunks of one provider answer and stop at the PCM data.
 * fmt is copied so the first answer can supply the streaming header. The four
 * already-read magic bytes are consumed from the prefix before the client. */
static esp_err_t tts_read_wav_head(tts_reader_t *reader,
                                   uint8_t fmt[16], bool *has_format,
                                   uint32_t *data_length)
{
    *has_format = false;
    *data_length = 0U;
    uint8_t head[12];
    if (tts_reader_read(reader, head, sizeof(head)) != ESP_OK) return ESP_FAIL;
    if (memcmp(head, "RIFF", 4U) != 0 || memcmp(head + 8U, "WAVE", 4U) != 0) {
        return ESP_FAIL;
    }
    for (unsigned chunks = 0U; chunks < 16U; ++chunks) {
        uint8_t chunk[8];
        if (tts_reader_read(reader, chunk, sizeof(chunk)) != ESP_OK) {
            return ESP_FAIL;
        }
        const uint32_t size = read_le32(chunk + 4U);
        const bool padded = (size & 1U) != 0U;
        if (memcmp(chunk, "fmt ", 4U) == 0) {
            if (size < 16U || size > 40U) return ESP_FAIL;
            uint8_t body[40];
            if (tts_reader_read(reader, body, size) != ESP_OK) return ESP_FAIL;
            memcpy(fmt, body, 16U);
            *has_format = true;
            if (padded) {
                uint8_t pad = 0U;
                if (tts_reader_read(reader, &pad, 1U) != ESP_OK) return ESP_FAIL;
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
            if (tts_reader_read(reader, skip, take) != ESP_OK) return ESP_FAIL;
            left -= (uint32_t)take;
        }
        if (padded) {
            uint8_t pad = 0U;
            if (tts_reader_read(reader, &pad, 1U) != ESP_OK) return ESP_FAIL;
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
                                  void *ctx, size_t *forwarded,
                                  tts_rx_stats_t *stats)
{
    const bool unknown = data_length == 0xffffffffU;
    uint32_t left = data_length;
    while (unknown || left > 0U) {
        if (http_aborted()) return ESP_ERR_INVALID_STATE;
        size_t want = capacity;
        if (!unknown && left < want) want = left;
        const int got = tts_rx_read(client, (char *)buffer, (int)want, stats);
        if (got < 0) return ESP_FAIL;
        if (got == 0) return unknown ? ESP_OK : ESP_FAIL;
        const esp_err_t result = write(ctx, buffer, (size_t)got);
        if (result != ESP_OK) return result;
        *forwarded += (size_t)got;
        if (!unknown) left -= (uint32_t)got;
    }
    return ESP_OK;
}

/* OpenAI-compatible speech streaming with response_format:"pcm" returns raw
 * PCM16 LE mono at 24 kHz (`audio/pcm`) with no container header. Wrap it in a
 * synthetic streaming WAV header so the browser and the device decoder reuse
 * the existing incremental WAV path. 24 kHz mono, 16-bit. */
static const uint8_t TTS_STREAM_PCM_FORMAT[16] = {
    0x01U, 0x00U, 0x01U, 0x00U, 0xc0U, 0x5dU, 0x00U, 0x00U,
    0x80U, 0xbbU, 0x00U, 0x00U, 0x02U, 0x00U, 0x10U, 0x00U,
};

typedef struct {
    esp_err_t (*start)(void *ctx);
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length);
    void *ctx;
    uint8_t format[16];
    bool have_format;
    bool started;
    bool failed;
    bool sse_mode;
    ykv_json_tts_sse_t sse;
} tts_stream_t;

static bool tts_stream_sse_pcm(const uint8_t *data, size_t length, void *ctx)
{
    tts_stream_t *stream = (tts_stream_t *)ctx;
    if (stream == NULL || length == 0U) return true;
    if (!stream->started) {
        if (stream->start(stream->ctx) != ESP_OK) {
            stream->failed = true;
            return false;
        }
        uint8_t header[44];
        tts_write_stream_header(header,
            stream->have_format ? stream->format : TTS_STREAM_PCM_FORMAT);
        if (stream->write(stream->ctx, header, sizeof(header)) != ESP_OK) {
            stream->failed = true;
            return false;
        }
        stream->started = true;
    }
    if (stream->write(stream->ctx, data, length) != ESP_OK) {
        stream->failed = true;
        return false;
    }
    return true;
}

/* Ask the provider for the whole answer and forward its PCM. The streaming
 * HTTP response (and its synthetic WAV header) is started right after the
 * first response bytes arrive, so playback begins without waiting for the
 * whole answer. Both the OpenAI streaming raw-PCM body and a complete WAV body
 * (from providers that ignore stream:true) are accepted. */
static esp_err_t tts_stream_piece(const ykv_llm_test_config_t *config,
                                  const char *piece, size_t request_size,
                                  unsigned speed_x100, uint8_t *buffer,
                                  tts_stream_t *stream,
                                  size_t *piece_forwarded, int *status_out)
{
    *piece_forwarded = 0U;
    tts_rx_stats_t rx;
    tts_rx_begin(&rx);
    esp_http_client_handle_t client = NULL;
    esp_err_t result = init_test_client(config, "/audio/speech",
                                        "application/json",
                                        "text/event-stream, audio/pcm, audio/wav",
                                        &client);
    if (result == ESP_OK) {
        const int64_t open_started = TTS_RX_NOW();
        result = esp_http_client_open(client, (int)(request_size - 1U));
        rx.open_us = TTS_RX_NOW() - open_started;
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
                config->model_id, config->voice_id, piece, speed_x100,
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
    if (result == ESP_OK) {
        const int64_t headers_started = TTS_RX_NOW();
        if (esp_http_client_fetch_headers(client) < 0) {
            result = ESP_ERR_HTTP_FETCH_HEADER;
        }
        rx.headers_us = TTS_RX_NOW() - headers_started;
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(client);
        if (status_out != NULL) *status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    bool is_wav = false;
    uint8_t prefix[4];
    uint32_t data_length = 0U;
    bool has_format = false;
    uint8_t chunk_format[16];
    if (result == ESP_OK) {
        /* Raw PCM is identified by any body that is not RIFF/WAVE. A RIFF
         * prefix that fails WAV parsing is an invalid stream, never PCM. */
        result = read_exact_http(client, prefix, sizeof(prefix));
        if (result == ESP_OK) {
            is_wav = memcmp(prefix, "RIFF", 4U) == 0;
            const bool sse_prefix =
                (prefix[0] == 'd' && prefix[1] == 'a' && prefix[2] == 't' && prefix[3] == 'a') ||
                (prefix[0] == 'e' && prefix[1] == 'v' && prefix[2] == 'e' && prefix[3] == 'n') ||
                (prefix[0] == ':' && prefix[1] == ' ');
            if (sse_prefix) {
                stream->sse_mode = true;
                ykv_json_tts_sse_init(&stream->sse);
                if (!stream->have_format) {
                    memcpy(stream->format, TTS_STREAM_PCM_FORMAT,
                           sizeof(stream->format));
                    stream->have_format = true;
                }
            }
            if (is_wav) {
                tts_reader_t reader = {
                    .client = client,
                    .prefix = prefix,
                    .prefix_length = sizeof(prefix),
                    .prefix_position = 0U,
                };
                result = tts_read_wav_head(&reader, chunk_format, &has_format,
                                           &data_length);
                if (result == ESP_OK && has_format) {
                    memcpy(stream->format, chunk_format,
                           sizeof(stream->format));
                    stream->have_format = true;
                }
            } else {
                memcpy(stream->format, TTS_STREAM_PCM_FORMAT,
                       sizeof(stream->format));
                stream->have_format = true;
            }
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
        if (is_wav) {
            result = tts_forward_data(client, data_length, buffer,
                                      TTS_STREAM_CHUNK, stream->write,
                                      stream->ctx, piece_forwarded, &rx);
        } else if (stream->sse_mode) {
            ykv_llm_sse_line_status_t st = ykv_json_tts_sse_feed(
                &stream->sse, (const char *)prefix, sizeof(prefix),
                tts_stream_sse_pcm, stream);
            if (st == YKV_LLM_SSE_INVALID || st == YKV_LLM_SSE_ABORT) {
                result = ESP_FAIL;
            }
            bool sse_done = st == YKV_LLM_SSE_DONE;
            while (result == ESP_OK && !sse_done && !stream->failed) {
                if (http_aborted()) { result = ESP_ERR_INVALID_STATE; break; }
                const int got = tts_rx_read(client, (char *)buffer,
                                            (int)TTS_STREAM_CHUNK, &rx);
                if (got < 0) { result = ESP_FAIL; break; }
                if (got == 0) break;
                st = ykv_json_tts_sse_feed(&stream->sse, (const char *)buffer,
                                           (size_t)got, tts_stream_sse_pcm,
                                           stream);
                if (st == YKV_LLM_SSE_INVALID || st == YKV_LLM_SSE_ABORT) {
                    result = ESP_FAIL;
                } else if (st == YKV_LLM_SSE_DONE) {
                    sse_done = true;
                }
            }
            if (result == ESP_OK && stream->failed) result = ESP_FAIL;
            if (result == ESP_OK && stream->started) {
                *piece_forwarded = 1U; /* audio reached the sink */
            }
        } else {
            /* The four bytes inspected for the RIFF magic are the first four
             * PCM bytes; forward them before the unknown-length body. */
            result = stream->write(stream->ctx, prefix, sizeof(prefix));
            if (result == ESP_OK) *piece_forwarded += sizeof(prefix);
            if (result == ESP_OK) {
                result = tts_forward_data(client, 0xffffffffU, buffer,
                                          TTS_STREAM_CHUNK, stream->write,
                                          stream->ctx, piece_forwarded, &rx);
            }
        }
    }
    if (client != NULL) {
        (void)esp_http_client_close(client);
        (void)esp_http_client_cleanup(client);
    }
    tts_rx_log(result == ESP_OK ? "panel" : "panel_error", &rx,
               status_out != NULL ? *status_out : 0, result);
    return result;
}

static esp_err_t tts_stream_request(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    const char *input, unsigned speed_x100, int *status_out,
    esp_err_t (*start)(void *ctx),
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length),
    void *ctx)
{
    if (status_out != NULL) *status_out = 0;
    if (config == NULL || input == NULL || start == NULL || write == NULL ||
        !ykv_tts_test_config_valid(config, allow_insecure_http)) {
        return ESP_ERR_INVALID_ARG;
    }
    bool has_text = false;
    for (const char *p = input; *p != '\0'; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            has_text = true;
            break;
        }
    }
    if (!has_text) return HTTP_STATUS_ERROR;
    uint8_t *buffer = (uint8_t *)malloc(TTS_STREAM_CHUNK);
    if (buffer == NULL) return ESP_ERR_NO_MEM;
    /* The provider is asked for the complete, unchanged input in one streaming
     * request. A transient connection failure is retried once only while
     * nothing has been forwarded yet; after the stream starts, the caller keeps
     * the already-delivered audio. */
    tts_stream_t stream;
    memset(&stream, 0, sizeof(stream));
    stream.start = start;
    stream.write = write;
    stream.ctx = ctx;
    const size_t request_size = ykv_json_tts_request_size(
        config->model_id, config->voice_id, input, speed_x100,
        config->extras, config->extra_count);
    size_t forwarded = 0U;
    esp_err_t result = ESP_OK;
    for (unsigned attempt = 1U; attempt <= 2U; ++attempt) {
        if (request_size == 0U || request_size > (size_t)INT32_MAX) {
            result = ESP_ERR_INVALID_ARG;
            break;
        }
        size_t request_forwarded = 0U;
        result = tts_stream_piece(config, input, request_size, speed_x100,
                                  buffer, &stream, &request_forwarded,
                                  status_out);
        forwarded += request_forwarded;
        if (result == ESP_OK) break;
        ESP_LOGW(TTS_TAG,
                 "attempt=%u status=%d err=%s forwarded=%u",
                 attempt, status_out != NULL ? *status_out : 0,
                 esp_err_to_name(result), (unsigned)request_forwarded);
        if (request_forwarded != 0U || stream.failed) break;
    }
    free(buffer);
    if (result == ESP_OK && (!stream.started || forwarded == 0U)) {
        result = HTTP_STATUS_ERROR;
    }
    if (result != ESP_OK) {
        ESP_LOGW(TTS_TAG, "stream failed after %u bytes: %s",
                 (unsigned)forwarded, esp_err_to_name(result));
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
    return tts_stream_request(config, allow_insecure_http, input, 100U,
                              status_out, start, write, ctx);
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

typedef struct {
    playback_t playback;
    ykv_wav_stream_t stream;
    bool stream_ok;
} direct_stream_ctx_t;

static esp_err_t direct_stream_start(void *opaque)
{
    (void)opaque;
    return ESP_OK;
}

static esp_err_t direct_stream_write(void *opaque, const uint8_t *data,
                                     size_t length)
{
    direct_stream_ctx_t *ctx = (direct_stream_ctx_t *)opaque;
    if (ctx == NULL || !ctx->stream_ok) return ESP_FAIL;
    if (!ykv_wav_stream_feed(&ctx->stream, data, length, play,
                             &ctx->playback)) {
        ctx->stream_ok = false;
        return ctx->playback.result != ESP_OK ? ctx->playback.result
                                               : ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t ykv_direct_speak(const ykv_app_config_t *config, const char *answer,
                           uint16_t playback_gain_percent,
                           esp_err_t (*start_playback)(void *ctx),
                           esp_err_t (*write_playback)(void *ctx, const uint8_t *data,
                                                       size_t length),
                           esp_err_t (*finish_playback)(void *ctx), void *ctx)
{
    if (config == NULL || answer == NULL || start_playback == NULL ||
        write_playback == NULL || finish_playback == NULL ||
        playback_gain_percent < YKV_TTS_PLAYBACK_GAIN_MIN_PERCENT ||
        playback_gain_percent > YKV_TTS_PLAYBACK_GAIN_MAX_PERCENT) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t *decode = (uint8_t *)malloc(YKV_TTS_DECODE_BUFFER_BYTES);
    ykv_llm_test_config_t *stream_config =
        (ykv_llm_test_config_t *)calloc(1U, sizeof(*stream_config));
    if (decode == NULL || stream_config == NULL) {
        free(decode);
        free(stream_config);
        (void)finish_playback(ctx);
        return ESP_ERR_NO_MEM;
    }
    ykv_llm_test_defaults(stream_config);
    (void)snprintf(stream_config->base_url, sizeof(stream_config->base_url),
                   "%s", config->tts.base_url);
    (void)snprintf(stream_config->model_id, sizeof(stream_config->model_id),
                   "%s", config->tts.model_id);
    (void)snprintf(stream_config->voice_id, sizeof(stream_config->voice_id),
                   "%s", config->voice_id);
    stream_config->timeout_s = config->tts.timeout_s;
    if (config->tts.authorization_value[0] != '\0') {
        stream_config->header_count = 1U;
        (void)snprintf(stream_config->headers[0].name,
                       sizeof(stream_config->headers[0].name),
                       "Authorization");
        (void)snprintf(stream_config->headers[0].value,
                       sizeof(stream_config->headers[0].value),
                       "%s", config->tts.authorization_value);
    }
    direct_stream_ctx_t direct;
    memset(&direct, 0, sizeof(direct));
    direct.playback.start = start_playback;
    direct.playback.write = write_playback;
    direct.playback.context = ctx;
    direct.playback.result = ESP_OK;
    direct.stream_ok = ykv_wav_stream_init_unknown_gain(
        &direct.stream, decode, YKV_TTS_DECODE_BUFFER_BYTES,
        playback_gain_percent);
    esp_err_t result = ESP_OK;
    if (!direct.stream_ok) {
        result = ESP_FAIL;
    } else {
        int status = 0;
        result = tts_stream_request(
            stream_config, config->network.allow_insecure_http, answer,
            config->tts_speed_x100, &status, direct_stream_start,
            direct_stream_write, &direct);
        size_t samples = 0U;
        if (result == ESP_OK &&
            (!direct.stream_ok ||
             !ykv_wav_stream_finish(&direct.stream, play, &direct.playback,
                                    &samples) ||
             samples == 0U)) {
            if (direct.playback.result == ESP_OK) direct.playback.result = ESP_FAIL;
            result = ESP_FAIL;
        }
        if (result == ESP_OK && direct.playback.result != ESP_OK) {
            result = direct.playback.result;
        }
    }
    const esp_err_t finished = finish_playback(ctx);
    if (result == ESP_OK && finished != ESP_OK) result = finished;
    ykv_llm_test_wipe(stream_config);
    free(stream_config);
    free(decode);
    return result;
}


/* ---- Early STT -> LLM -> TTS streaming request API ------------------------ */
/* Each request body is streamed with Transfer-Encoding: chunked so its text is
 * appended while the previous stage is still producing deltas. The final JSON
 * tail is written before the response is read; providers that require a
 * complete JSON body therefore see the complete body before producing output.
 * Request bodies use the exact same allocation-free JSON writers as the
 * single-shot path. */
struct ykv_llm_stream_request_s {
    const ykv_llm_test_config_t *config;
    esp_http_client_handle_t client;
    bool open;
    bool failed;
    bool has_text;
    int *status_out;
    size_t bytes;
};

struct ykv_tts_stream_request_s {
    ykv_llm_test_config_t config;
    esp_http_client_handle_t client;
    bool open;
    bool failed;
    int *status_out;
    esp_err_t (*start)(void *ctx);
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length);
    void *ctx;
    tts_stream_t stream;
    bool started;
    size_t bytes;
    bool has_text;
};

/* Writes transfer-encoding chunk framing around JSON body pieces. */
static esp_err_t open_chunked_post(const ykv_llm_test_config_t *config,
                                   const char *suffix, const char *content_type,
                                   const char *accept,
                                   esp_http_client_handle_t *out)
{
    esp_err_t result = init_test_client(config, suffix, content_type, accept, out);
    if (result == ESP_OK) result = esp_http_client_open(*out, -1);
    return result;
}

/* Memory sink + HTTP chunk writer adapter. */
typedef struct {
    esp_http_client_handle_t client;
    char buffer[512];
    size_t used;
    bool ok;
} chunk_piece_t;

static bool chunk_piece_sink(const void *data, size_t length, void *ctx)
{
    chunk_piece_t *piece = (chunk_piece_t *)ctx;
    if (piece == NULL || !piece->ok) return false;
    const uint8_t *source = (const uint8_t *)data;
    while (length > 0U) {
        const size_t space = sizeof(piece->buffer) - piece->used;
        const size_t take = length < space ? length : space;
        memcpy(piece->buffer + piece->used, source, take);
        piece->used += take;
        source += take;
        length -= take;
        if (piece->used == sizeof(piece->buffer)) {
            if (write_chunk(piece->client, (const uint8_t *)piece->buffer,
                            piece->used) != ESP_OK) {
                piece->ok = false;
                return false;
            }
            piece->used = 0U;
        }
    }
    return true;
}

static esp_err_t chunk_piece_finish(chunk_piece_t *piece)
{
    if (!piece->ok) return ESP_ERR_HTTP_WRITE_DATA;
    if (piece->used != 0U) {
        const esp_err_t result = write_chunk(piece->client,
                                             (const uint8_t *)piece->buffer,
                                             piece->used);
        piece->used = 0U;
        if (result != ESP_OK) { piece->ok = false; return result; }
    }
    return ESP_OK;
}

static esp_err_t chunked_end(esp_http_client_handle_t client)
{
    static const char final_chunk[] = "0\r\n\r\n";
    return write_all(client, (const uint8_t *)final_chunk,
                     sizeof(final_chunk) - 1U);
}

static size_t llm_stream_text_writer(ykv_json_sink_fn sink, void *ctx,
                                     const char *text, size_t length)
{
    if (length == 0U) return 0U;
    char *copy = (char *)malloc(length + 1U);
    if (copy == NULL) return 0U;
    memcpy(copy, text, length);
    copy[length] = '\0';
    const size_t n = ykv_json_stream_llm_text(copy, sink, ctx);
    memset(copy, 0, length + 1U);
    free(copy);
    return n;
}

static size_t tts_stream_text_writer(ykv_json_sink_fn sink, void *ctx,
                                     const char *text, size_t length)
{
    return llm_stream_text_writer(sink, ctx, text, length);
}

ykv_llm_stream_request_t *ykv_llm_stream_begin(
    const ykv_llm_test_config_t *config, const char *transcript,
    int *status_out, ykv_text_delta_fn on_delta, void *ctx)
{
    (void)transcript;
    (void)on_delta;
    (void)ctx;
    if (status_out != NULL) *status_out = 0;
    if (config == NULL) return NULL;
    ykv_llm_stream_request_t *req =
        (ykv_llm_stream_request_t *)calloc(1U, sizeof(*req));
    if (req == NULL) return NULL;
    req->config = config;
    req->status_out = status_out;
    return req;
}

void ykv_tts_stream_free(ykv_tts_stream_request_t *stream);

void ykv_llm_stream_free(ykv_llm_stream_request_t *stream)
{
    if (stream == NULL) return;
    if (stream->client != NULL) {
        (void)esp_http_client_close(stream->client);
        (void)esp_http_client_cleanup(stream->client);
    }
    memset(stream, 0, sizeof(*stream));
    free(stream);
}

static esp_err_t llm_stream_ensure_open(ykv_llm_stream_request_t *req)
{
    if (req->open) return ESP_OK;
    esp_err_t result = open_chunked_post(req->config, "/chat/completions",
                                         "application/json",
                                         "text/event-stream, application/json",
                                         &req->client);
    if (result != ESP_OK) return result;
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = req->client;
    piece.ok = true;
    if (ykv_json_stream_llm_head(req->config->model_id,
                                 ykv_llm_test_system_prompt(req->config),
                                 chunk_piece_sink, &piece) == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    result = chunk_piece_finish(&piece);
    if (result != ESP_OK) return result;
    req->open = true;
    return ESP_OK;
}

esp_err_t ykv_llm_stream_text(ykv_llm_stream_request_t *stream,
                              const char *text, size_t length)
{
    if (stream == NULL || text == NULL || stream->failed) return ESP_FAIL;
    if (length == 0U) return ESP_OK;
    esp_err_t result = llm_stream_ensure_open(stream);
    if (result != ESP_OK) { stream->failed = true; return result; }
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = stream->client;
    piece.ok = true;
    const size_t n = llm_stream_text_writer(chunk_piece_sink, &piece, text,
                                            length);
    if (n == 0U) { stream->failed = true; return ESP_ERR_INVALID_ARG; }
    stream->bytes += n;
    result = chunk_piece_finish(&piece);
    if (result != ESP_OK) stream->failed = true;
    return result;
}

esp_err_t ykv_llm_stream_run(ykv_llm_stream_request_t *stream,
                             char *answer, size_t answer_size,
                             ykv_text_delta_fn on_delta, void *ctx)
{
    if (stream == NULL || answer == NULL || answer_size < 2U)
        return ESP_ERR_INVALID_ARG;
    if (stream->failed) { answer[0] = '\0'; return ESP_FAIL; }
    esp_err_t result = llm_stream_ensure_open(stream);
    if (result != ESP_OK) { answer[0] = '\0'; return result; }
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = stream->client;
    piece.ok = true;
    if (ykv_json_stream_llm_tail(stream->config->extras,
                                 stream->config->extra_count,
                                 chunk_piece_sink, &piece) == 0U) {
        answer[0] = '\0';
        return ESP_ERR_INVALID_ARG;
    }
    result = chunk_piece_finish(&piece);
    if (result == ESP_OK) result = chunked_end(stream->client);
    if (result == ESP_OK) {
        if (esp_http_client_fetch_headers(stream->client) < 0) {
            result = ESP_ERR_HTTP_FETCH_HEADER;
        }
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(stream->client);
        if (stream->status_out != NULL) *stream->status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        result = read_llm_answer_cb(stream->client, answer, answer_size,
                                    YKV_HTTP_RESPONSE_MAX, on_delta, ctx);
    }
    if (result != ESP_OK) answer[0] = '\0';
    return result;
}

ykv_tts_stream_request_t *ykv_tts_stream_begin(
    const ykv_llm_test_config_t *config, int *status_out,
    esp_err_t (*start)(void *ctx),
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length),
    void *ctx)
{
    if (status_out != NULL) *status_out = 0;
    if (config == NULL || start == NULL || write == NULL) return NULL;
    ykv_tts_stream_request_t *req =
        (ykv_tts_stream_request_t *)calloc(1U, sizeof(*req));
    if (req == NULL) return NULL;
    ykv_llm_test_defaults(&req->config);
    req->config = *config;
    req->config.system_prompt = NULL;
    req->status_out = status_out;
    req->start = start;
    req->write = write;
    req->ctx = ctx;
    req->stream.start = start;
    req->stream.write = write;
    req->stream.ctx = ctx;
    req->stream.sse_mode = true;
    ykv_json_tts_sse_init(&req->stream.sse);
    return req;
}

void ykv_tts_stream_free(ykv_tts_stream_request_t *stream)
{
    if (stream == NULL) return;
    if (stream->client != NULL) {
        (void)esp_http_client_close(stream->client);
        (void)esp_http_client_cleanup(stream->client);
    }
    memset(stream, 0, sizeof(*stream));
    free(stream);
}

static esp_err_t tts_stream_ensure_open(ykv_tts_stream_request_t *req)
{
    if (req->open) return ESP_OK;
    esp_err_t result = open_chunked_post(&req->config, "/audio/speech",
                                         "application/json",
                                         "text/event-stream, audio/pcm, audio/wav",
                                         &req->client);
    if (result != ESP_OK) return result;
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = req->client;
    piece.ok = true;
    if (ykv_json_stream_tts_head(req->config.model_id, req->config.voice_id,
                                 chunk_piece_sink, &piece) == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    result = chunk_piece_finish(&piece);
    if (result != ESP_OK) return result;
    req->open = true;
    return ESP_OK;
}

esp_err_t ykv_tts_stream_text(ykv_tts_stream_request_t *stream,
                              const char *text, size_t length)
{
    if (stream == NULL || text == NULL || stream->failed) return ESP_FAIL;
    if (length == 0U) return ESP_OK;
    esp_err_t result = tts_stream_ensure_open(stream);
    if (result != ESP_OK) { stream->failed = true; return result; }
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = stream->client;
    piece.ok = true;
    const size_t n = tts_stream_text_writer(chunk_piece_sink, &piece, text,
                                            length);
    if (n == 0U) { stream->failed = true; return ESP_ERR_INVALID_ARG; }
    stream->has_text = true;
    stream->bytes += n;
    result = chunk_piece_finish(&piece);
    if (result != ESP_OK) stream->failed = true;
    return result;
}

esp_err_t ykv_tts_stream_run(ykv_tts_stream_request_t *stream)
{
    if (stream == NULL) return ESP_ERR_INVALID_ARG;
    if (stream->failed) return ESP_FAIL;
    tts_rx_stats_t rx;
    tts_rx_begin(&rx);
    esp_err_t result = tts_stream_ensure_open(stream);
    if (result != ESP_OK) return result;
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = stream->client;
    piece.ok = true;
    if (ykv_json_stream_tts_tail(stream->config.extras,
                                 stream->config.extra_count, 100U,
                                 chunk_piece_sink, &piece) == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    result = chunk_piece_finish(&piece);
    if (result == ESP_OK) result = chunked_end(stream->client);
    if (result == ESP_OK) {
        const int64_t headers_started = TTS_RX_NOW();
        if (esp_http_client_fetch_headers(stream->client) < 0) {
            result = ESP_ERR_HTTP_FETCH_HEADER;
        }
        rx.headers_us = TTS_RX_NOW() - headers_started;
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(stream->client);
        if (stream->status_out != NULL) *stream->status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        uint8_t *buffer = (uint8_t *)malloc(TTS_STREAM_CHUNK);
        if (buffer == NULL) result = ESP_ERR_NO_MEM;
        else {
            bool done = false;
            while (result == ESP_OK && !done && !stream->stream.failed) {
                const int got = tts_rx_read(stream->client, (char *)buffer,
                                            (int)TTS_STREAM_CHUNK, &rx);
                if (got < 0) { result = ESP_FAIL; break; }
                if (got == 0) break;
                const ykv_llm_sse_line_status_t st = ykv_json_tts_sse_feed(
                    &stream->stream.sse, (const char *)buffer, (size_t)got,
                    tts_stream_sse_pcm, &stream->stream);
                if (st == YKV_LLM_SSE_INVALID || st == YKV_LLM_SSE_ABORT) {
                    result = ESP_FAIL;
                } else if (st == YKV_LLM_SSE_DONE) {
                    done = true;
                }
            }
            if (result == ESP_OK && stream->stream.failed) result = ESP_FAIL;
            free(buffer);
        }
    }
    if (result == ESP_OK && !stream->stream.started) result = HTTP_STATUS_ERROR;
    tts_rx_log(result == ESP_OK ? "pipeline" : "pipeline_error", &rx,
               stream->status_out != NULL ? *stream->status_out : 0, result);
    return result;
}

static esp_err_t llm_stream_finish_only(ykv_llm_stream_request_t *stream)
{
    chunk_piece_t piece;
    memset(&piece, 0, sizeof(piece));
    piece.client = stream->client;
    piece.ok = true;
    if (ykv_json_stream_llm_tail(stream->config->extras,
                                 stream->config->extra_count,
                                 chunk_piece_sink, &piece) == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t result = chunk_piece_finish(&piece);
    if (result == ESP_OK) result = chunked_end(stream->client);
    return result;
}

/* Bridge: LLM first delta opens TTS stream request and appends text; after LLM
 * ends the TTS request tail is sent and its SSE audio is decoded to playback. */
typedef struct {
    ykv_tts_stream_request_t *tts;
} llm_tts_bridge_t;

static bool llm_delta_to_tts(const char *text, size_t length, void *ctx)
{
    llm_tts_bridge_t *bridge = (llm_tts_bridge_t *)ctx;
    if (bridge == NULL || bridge->tts == NULL) return true;
    return ykv_tts_stream_text(bridge->tts, text, length) == ESP_OK;
}

esp_err_t ykv_pipeline_llm_tts_stream(
    const ykv_llm_test_config_t *llm_config,
    const ykv_tts_stream_request_t *tts_template,
    const char *transcript, char *answer, size_t answer_size,
    int *llm_status_out, ykv_text_delta_fn on_llm_delta, void *llm_ctx,
    ykv_tts_stream_request_t *tts_stream)
{
    (void)tts_template;
    if (llm_config == NULL || transcript == NULL || answer == NULL ||
        answer_size < 2U) return ESP_ERR_INVALID_ARG;
    (void)on_llm_delta;
    (void)llm_ctx;
    llm_tts_bridge_t bridge = {.tts = tts_stream};
    ykv_llm_stream_request_t *llm = ykv_llm_stream_begin(
        llm_config, transcript, llm_status_out, NULL, NULL);
    if (llm == NULL) return ESP_ERR_NO_MEM;
    esp_err_t result = ykv_llm_stream_text(llm, transcript, strlen(transcript));
    if (result == ESP_OK) result = llm_stream_finish_only(llm);
    if (result == ESP_OK) {
        if (esp_http_client_fetch_headers(llm->client) < 0) {
            result = ESP_ERR_HTTP_FETCH_HEADER;
        }
    }
    if (result == ESP_OK) {
        const int status = esp_http_client_get_status_code(llm->client);
        if (llm_status_out != NULL) *llm_status_out = status;
        if (status < 200 || status >= 300) result = HTTP_STATUS_ERROR;
    }
    if (result == ESP_OK) {
        result = read_llm_answer_cb(llm->client, answer, answer_size,
                                    YKV_HTTP_RESPONSE_MAX,
                                    llm_delta_to_tts, &bridge);
    }
    if (result != ESP_OK) answer[0] = '\0';
    ykv_llm_stream_free(llm);
    return result;
}

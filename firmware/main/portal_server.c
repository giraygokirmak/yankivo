#include "portal_server.h"
#include "audio.h"
#include "json_protocol.h"
#include "llm_client.h"
#include "llm_test_config.h"
#include "llm_test_store.h"
#include "uart_bridge.h"
#include "wake.h"
#include "wav.h"
#include "wifi_mgmt.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t portal_html_start[] __asm("_binary_portal_html_gz_start");
extern const uint8_t portal_html_end[] __asm("_binary_portal_html_gz_end");

static httpd_handle_t s_server;
static ykv_app_config_t *s_config;
static portal_callbacks_t s_callbacks;
static SemaphoreHandle_t s_lock;
static uint32_t s_generation;

static const char CONTENT_SECURITY_POLICY[] =
    "default-src 'none'; style-src 'unsafe-inline'; "
    "script-src 'unsafe-inline'; connect-src 'self'; media-src 'self' blob:; "
    "base-uri 'none'; form-action 'self'; frame-ancestors 'none'";

static void safe_headers(httpd_req_t *request)
{
    (void)httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    (void)httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    (void)httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
    (void)httpd_resp_set_hdr(request, "Content-Security-Policy", CONTENT_SECURITY_POLICY);
}

static esp_err_t send_json(httpd_req_t *request, const char *status, const char *json)
{
    safe_headers(request);
    (void)httpd_resp_set_type(request, "application/json");
    (void)httpd_resp_set_status(request, status);
    return httpd_resp_sendstr(request, json);
}

static esp_err_t root_get(httpd_req_t *request)
{
    safe_headers(request);
    (void)httpd_resp_set_type(request, "text/html");
    (void)httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
    return httpd_resp_send(request, (const char *)portal_html_start,
                           (ssize_t)(portal_html_end - portal_html_start));
}

static esp_err_t favicon_get(httpd_req_t *request)
{
    safe_headers(request);
    return httpd_resp_send(request, NULL, 0);
}

static esp_err_t config_get(httpd_req_t *request)
{
    char *json = (char *)malloc(APP_CONFIG_POST_MAX);
    ykv_app_config_t *copy = (ykv_app_config_t *)malloc(sizeof(*copy));
    if (json == NULL || copy == NULL) {
        free(json);
        free(copy);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(copy, s_config, sizeof(*copy));
    (void)xSemaphoreGive(s_lock);
    const bool ok = ykv_app_config_public_json(copy, json, APP_CONFIG_POST_MAX);
    memset(copy, 0, sizeof(*copy));
    free(copy);
    const esp_err_t result = ok
        ? send_json(request, "200 OK", json)
        : send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    free(json);
    return result;
}

static esp_err_t request_error(httpd_req_t *request, const char *status,
                               const char *reason, const char *field)
{
    char message[320];
    (void)snprintf(message, sizeof(message),
                   "{\"error\":\"%s\"%s%s%s}", reason,
                   field != NULL ? ",\"field\":\"" : "",
                   field != NULL ? field : "",
                   field != NULL ? "\"" : "");
    return send_json(request, status, message);
}

/* Sends the transport error itself and returns false on failure. */
static bool read_json_body(httpd_req_t *request, char **body_out, size_t *used_out)
{
    if (request->content_len == 0U) {
        (void)request_error(request, "411 Length Required", "body_required", "body");
        return false;
    }
    if (request->content_len > APP_CONFIG_POST_MAX) {
        (void)request_error(request, "413 Content Too Large", "too_large", "body");
        return false;
    }
    char content_type[64];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", content_type,
                                    sizeof(content_type)) != ESP_OK ||
        strncmp(content_type, "application/json", 16U) != 0 ||
        (content_type[16] != '\0' && content_type[16] != ';' && content_type[16] != ' ')) {
        (void)request_error(request, "415 Unsupported Media Type", "json_required", "Content-Type");
        return false;
    }
    char *body = (char *)malloc(request->content_len + 1U);
    if (body == NULL) {
        (void)request_error(request, "503 Service Unavailable", "memory", NULL);
        return false;
    }
    size_t used = 0U;
    esp_err_t receive_result = ESP_OK;
    unsigned timeouts = 0U;
    while (used < request->content_len && timeouts++ < 3U) {
        const int received = httpd_req_recv(request, body + used, request->content_len - used);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (received <= 0) { receive_result = ESP_FAIL; break; }
        used += (size_t)received;
        timeouts = 0U;
    }
    if (receive_result != ESP_OK || used != request->content_len) {
        memset(body, 0, request->content_len);
        free(body);
        (void)request_error(request, "400 Bad Request", "short_body", "body");
        return false;
    }
    *body_out = body;
    *used_out = used;
    return true;
}

static esp_err_t publish_candidate(httpd_req_t *request, const ykv_app_config_t *candidate,
                                   bool include_stage_fields)
{
    char publish_error[80] = "persistence_failed";
    char saved_json[128];
    uint32_t generation = 0U;
    const esp_err_t saved = s_callbacks.publish != NULL
        ? s_callbacks.publish(candidate, publish_error, sizeof(publish_error), &generation)
        : ESP_ERR_NOT_SUPPORTED;
    if (saved == ESP_OK) {
        /* Publish only after successful persistence. The portal owns this private
         * snapshot until deferred restart; main does not mutate candidate. */
        memcpy(s_config, candidate, sizeof(*s_config));
        s_generation = generation;
    }
    if (saved == ESP_ERR_INVALID_STATE) {
        return send_json(request, "409 Conflict", "{\"error\":\"turn_busy\"}");
    }
    if (saved != ESP_OK) {
        char error_json[128];
        (void)snprintf(error_json, sizeof(error_json), "{\"error\":\"%s\"}", publish_error);
        return send_json(request, "503 Service Unavailable", error_json);
    }
    if (include_stage_fields) {
        (void)snprintf(saved_json, sizeof(saved_json),
                       "{\"saved\":true,\"generation\":%lu,\"wifi_ready\":%s,\"complete\":%s}",
                       (unsigned long)generation,
                       ykv_app_config_wifi_ready(candidate) ? "true" : "false",
                       ykv_app_config_complete(candidate, NULL, 0U) ? "true" : "false");
    } else {
        (void)snprintf(saved_json, sizeof(saved_json), "{\"saved\":true,\"generation\":%lu}",
                       (unsigned long)generation);
    }
    return send_json(request, "200 OK", saved_json);
}

static esp_err_t config_post_impl(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body(request, &body, &used)) return ESP_OK;
    ykv_app_config_t *candidate = (ykv_app_config_t *)malloc(sizeof(*candidate));
    ykv_app_config_t *snapshot = (ykv_app_config_t *)malloc(sizeof(*snapshot));
    if (candidate == NULL || snapshot == NULL) {
        memset(body, 0, used);
        free(body); free(candidate); free(snapshot);
        return request_error(request, "503 Service Unavailable", "memory", NULL);
    }
    memcpy(snapshot, s_config, sizeof(*snapshot));
    ykv_config_input_error_t error = {0};
    const ykv_config_input_status_t parsed = ykv_app_config_apply_json(
        snapshot, body, used, candidate, &error);
    memset(body, 0, used);
    memset(snapshot, 0, sizeof(*snapshot));
    free(snapshot); free(body);
    if (parsed != YKV_CONFIG_INPUT_OK) {
        char status_text[40];
        (void)snprintf(status_text, sizeof(status_text), "%d Invalid Configuration",
                       parsed == YKV_CONFIG_INPUT_TOO_LARGE ? 413 : 400);
        /* error.field names a static logical setting, never its submitted value. */
        const esp_err_t result = request_error(request, status_text,
                                              ykv_config_input_status_name(parsed), error.field);
        memset(candidate, 0, sizeof(*candidate));
        free(candidate);
        return result;
    }
    const esp_err_t result = publish_candidate(request, candidate, false);
    memset(candidate, 0, sizeof(*candidate));
    free(candidate);
    return result;
}

/* Serialize the entire validation/persistence/publication/response operation,
 * not just the public snapshot: two HTTP writers cannot reuse a generation. */
static esp_err_t config_post(httpd_req_t *request)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    const esp_err_t result = config_post_impl(request);
    (void)xSemaphoreGive(s_lock);
    return result;
}

/* First-setup Wi-Fi step: only the strict Wi-Fi object is accepted, so the
 * staged record can be persisted before service settings exist. */
static esp_err_t wifi_post_impl(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body(request, &body, &used)) return ESP_OK;
    ykv_app_config_t *candidate = (ykv_app_config_t *)malloc(sizeof(*candidate));
    ykv_app_config_t *snapshot = (ykv_app_config_t *)malloc(sizeof(*snapshot));
    if (candidate == NULL || snapshot == NULL) {
        memset(body, 0, used);
        free(body); free(candidate); free(snapshot);
        return request_error(request, "503 Service Unavailable", "memory", NULL);
    }
    memcpy(snapshot, s_config, sizeof(*snapshot));
    ykv_config_input_error_t error = {0};
    const ykv_config_input_status_t parsed = ykv_app_config_apply_wifi_json(
        snapshot, body, used, candidate, &error);
    memset(body, 0, used);
    memset(snapshot, 0, sizeof(*snapshot));
    free(snapshot); free(body);
    if (parsed != YKV_CONFIG_INPUT_OK) {
        char status_text[40];
        (void)snprintf(status_text, sizeof(status_text), "%d Invalid Configuration",
                       parsed == YKV_CONFIG_INPUT_TOO_LARGE ? 413 : 400);
        const esp_err_t result = request_error(request, status_text,
                                              ykv_config_input_status_name(parsed), error.field);
        memset(candidate, 0, sizeof(*candidate));
        free(candidate);
        return result;
    }
    const esp_err_t result = publish_candidate(request, candidate, true);
    memset(candidate, 0, sizeof(*candidate));
    free(candidate);
    return result;
}

static esp_err_t wifi_post(httpd_req_t *request)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    const esp_err_t result = wifi_post_impl(request);
    (void)xSemaphoreGive(s_lock);
    return result;
}

static esp_err_t wifi_scan_get(httpd_req_t *request)
{
    if (s_callbacks.scan == NULL) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"scan_failed\"}");
    }
    ykv_wifi_scan_entry_t entries[YKV_PROVISION_SCAN_MAX];
    size_t count = 0U;
    if (s_callbacks.scan(entries, YKV_PROVISION_SCAN_MAX, &count) != ESP_OK ||
        count > YKV_PROVISION_SCAN_MAX) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"scan_failed\"}");
    }
    const size_t capacity = 1024U + YKV_PROVISION_SCAN_MAX * 256U;
    char *json = (char *)malloc(capacity);
    if (json == NULL) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool ok = ykv_provision_scan_json(entries, count, json, capacity);
    const esp_err_t result = ok
        ? send_json(request, "200 OK", json)
        : send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    free(json);
    return result;
}

static esp_err_t diagnostics_get(httpd_req_t *request)
{
    char ip[24];
    (void)wifi_mgmt_sta_ip(ip, sizeof(ip));
    int rssi = 0;
    const bool rssi_valid = wifi_mgmt_sta_rssi(&rssi);
    uint32_t generation = 0U;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    generation = s_generation;
    (void)xSemaphoreGive(s_lock);
    const esp_app_desc_t *description = esp_app_get_description();
    char json[640];
    const bool ok = ykv_provision_diagnostics_json(
        json, sizeof(json),
        description != NULL ? description->version : "unknown",
        wifi_mgmt_sta_connected(), wifi_mgmt_ap_active(),
        ip, rssi_valid, rssi,
        wifi_mgmt_join_state(), wifi_mgmt_last_error(),
        generation,
        (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT),
        (size_t)(portal_html_end - portal_html_start));
    if (!ok) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    }
    return send_json(request, "200 OK", json);
}

static esp_err_t turn_post(httpd_req_t *request)
{
    if (request->content_len != 0U) {
        return request_error(request, "400 Bad Request", "body_not_accepted", "body");
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool complete = ykv_app_config_complete(s_config, NULL, 0U);
    (void)xSemaphoreGive(s_lock);
    if (!complete) return send_json(request, "409 Conflict", "{\"error\":\"incomplete\"}");
    if (!wifi_mgmt_sta_connected()) {
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    if (s_callbacks.trigger_turn == NULL || !s_callbacks.trigger_turn()) {
        return send_json(request, "409 Conflict", "{\"error\":\"turn_busy\"}");
    }
    return send_json(request, "202 Accepted", "{\"accepted\":true}");
}

static bool current_allow_insecure(void)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool allow = s_config->network.allow_insecure_http;
    (void)xSemaphoreGive(s_lock);
    return allow;
}

static esp_err_t test_config_get(httpd_req_t *request, const char *key)
{
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    char *json = (char *)malloc(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    if (config == NULL || json == NULL) {
        free(config);
        free(json);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    (void)ykv_llm_test_store_load_key(key, config, NULL);
    const bool ok = ykv_llm_test_public_json(config, json,
                                             YKV_LLM_TEST_PUBLIC_JSON_MAX);
    ykv_llm_test_wipe(config);
    free(config);
    const esp_err_t result = ok
        ? send_json(request, "200 OK", json)
        : send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    free(json);
    return result;
}

static esp_err_t test_config_post(httpd_req_t *request, const char *key,
                                  bool require_voice)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body(request, &body, &used)) return ESP_OK;
    ykv_llm_test_config_t *current =
        (ykv_llm_test_config_t *)malloc(sizeof(*current));
    ykv_llm_test_config_t *candidate =
        (ykv_llm_test_config_t *)malloc(sizeof(*candidate));
    if (current == NULL || candidate == NULL) {
        memset(body, 0, used);
        free(body); free(current); free(candidate);
        return request_error(request, "503 Service Unavailable", "memory", NULL);
    }
    ykv_llm_test_defaults(current);
    (void)ykv_llm_test_store_load_key(key, current, NULL);
    const bool allow = current_allow_insecure();
    ykv_config_input_error_t error = {0};
    ykv_config_input_status_t parsed = ykv_llm_test_apply_json(
        current, body, used, allow, candidate, &error);
    memset(body, 0, used);
    free(body);
    if (parsed == YKV_CONFIG_INPUT_OK && require_voice &&
        !ykv_tts_test_config_valid(candidate, allow)) {
        parsed = YKV_CONFIG_INPUT_INCOMPLETE;
        error.field = "voice_id";
    }
    if (parsed != YKV_CONFIG_INPUT_OK) {
        char status_text[40];
        (void)snprintf(status_text, sizeof(status_text), "%d Invalid Configuration",
                       parsed == YKV_CONFIG_INPUT_TOO_LARGE ? 413 : 400);
        ykv_llm_test_wipe(current);
        ykv_llm_test_wipe(candidate);
        free(current); free(candidate);
        return request_error(request, status_text,
                             ykv_config_input_status_name(parsed), error.field);
    }
    const char *store_error = NULL;
    const ykv_llm_test_store_status_t saved =
        ykv_llm_test_store_save_key(key, candidate, &store_error);
    ykv_llm_test_wipe(current);
    ykv_llm_test_wipe(candidate);
    free(current); free(candidate);
    if (saved != YKV_LLM_TEST_STORE_OK) {
        char error_json[96];
        (void)snprintf(error_json, sizeof(error_json), "{\"error\":\"%s\"}",
                       store_error != NULL ? store_error : "store_write");
        return send_json(request, "503 Service Unavailable", error_json);
    }
    return send_json(request, "200 OK", "{\"saved\":true}");
}

static esp_err_t test_config_delete(httpd_req_t *request, const char *key)
{
    if (request->content_len != 0U) {
        return request_error(request, "400 Bad Request", "body_not_accepted", "body");
    }
    const char *store_error = NULL;
    if (ykv_llm_test_store_clear_key(key, &store_error) != YKV_LLM_TEST_STORE_OK) {
        char error_json[96];
        (void)snprintf(error_json, sizeof(error_json), "{\"error\":\"%s\"}",
                       store_error != NULL ? store_error : "store_erase");
        return send_json(request, "503 Service Unavailable", error_json);
    }
    return send_json(request, "200 OK", "{\"cleared\":true}");
}

static esp_err_t llm_test_config_get(httpd_req_t *request)
{
    return test_config_get(request, YKV_LLM_TEST_STORE_KEY);
}

static esp_err_t llm_test_config_post(httpd_req_t *request)
{
    return test_config_post(request, YKV_LLM_TEST_STORE_KEY, false);
}

static esp_err_t llm_test_config_delete(httpd_req_t *request)
{
    return test_config_delete(request, YKV_LLM_TEST_STORE_KEY);
}

static esp_err_t tts_test_config_get(httpd_req_t *request)
{
    return test_config_get(request, YKV_TTS_TEST_STORE_KEY);
}

static esp_err_t tts_test_config_post(httpd_req_t *request)
{
    return test_config_post(request, YKV_TTS_TEST_STORE_KEY, true);
}

static esp_err_t tts_test_config_delete(httpd_req_t *request)
{
    return test_config_delete(request, YKV_TTS_TEST_STORE_KEY);
}

static esp_err_t stt_test_config_get(httpd_req_t *request)
{
    return test_config_get(request, YKV_STT_TEST_STORE_KEY);
}

static esp_err_t stt_test_config_post(httpd_req_t *request)
{
    return test_config_post(request, YKV_STT_TEST_STORE_KEY, false);
}

static esp_err_t stt_test_config_delete(httpd_req_t *request)
{
    return test_config_delete(request, YKV_STT_TEST_STORE_KEY);
}

static esp_err_t send_upstream_error(httpd_req_t *request, int upstream_status)
{
    if (upstream_status >= 100 &&
        (upstream_status < 200 || upstream_status >= 300)) {
        char error_json[96];
        (void)snprintf(error_json, sizeof(error_json),
                       "{\"ok\":false,\"error\":\"upstream_status\",\"status\":%d}",
                       upstream_status);
        return send_json(request, "502 Bad Gateway", error_json);
    }
    if (upstream_status >= 200 && upstream_status < 300) {
        return send_json(request, "502 Bad Gateway",
                         "{\"ok\":false,\"error\":\"invalid_response\"}");
    }
    return send_json(request, "502 Bad Gateway",
                     "{\"ok\":false,\"error\":\"request_failed\"}");
}

static esp_err_t llm_test_request_post(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body(request, &body, &used)) return ESP_OK;
    char *prompt = (char *)malloc(YKV_LLM_TEST_PROMPT_MAX + 1U);
    if (prompt == NULL) {
        memset(body, 0, used);
        free(body);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool parsed_prompt = ykv_llm_test_parse_prompt(body, used, prompt,
                                                         YKV_LLM_TEST_PROMPT_MAX + 1U);
    memset(body, 0, used);
    free(body);
    if (!parsed_prompt) {
        memset(prompt, 0, YKV_LLM_TEST_PROMPT_MAX + 1U);
        free(prompt);
        return request_error(request, "400 Bad Request", "invalid_input", "input");
    }
    if (!wifi_mgmt_sta_connected()) {
        memset(prompt, 0, YKV_LLM_TEST_PROMPT_MAX + 1U);
        free(prompt);
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    char *answer = (char *)malloc(APP_CONFIG_TEXT_MAX + 1U);
    if (config == NULL || answer == NULL) {
        memset(prompt, 0, YKV_LLM_TEST_PROMPT_MAX + 1U);
        free(prompt); free(config); free(answer);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load(config, NULL);
    const bool allow = current_allow_insecure();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_llm_test_config_valid(config, allow)) {
        memset(prompt, 0, YKV_LLM_TEST_PROMPT_MAX + 1U);
        ykv_llm_test_wipe(config);
        memset(answer, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(prompt); free(config); free(answer);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    int upstream_status = 0;
    const esp_err_t result = ykv_llm_test_chat(config, allow, prompt, answer,
                                               APP_CONFIG_TEXT_MAX + 1U,
                                               &upstream_status);
    memset(prompt, 0, YKV_LLM_TEST_PROMPT_MAX + 1U);
    ykv_llm_test_wipe(config);
    free(prompt);
    free(config);
    if (result != ESP_OK) {
        memset(answer, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(answer);
        return send_upstream_error(request, upstream_status);
    }
    const size_t answer_length = strlen(answer);
    const size_t escaped_size = answer_length * 6U + 1U;
    char *escaped = (char *)malloc(escaped_size);
    char *response = (char *)malloc(escaped_size + 96U);
    if (escaped == NULL || response == NULL) {
        free(escaped); free(response);
        memset(answer, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(answer);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool escaped_ok = ykv_json_escape(answer, escaped, escaped_size);
    memset(answer, 0, APP_CONFIG_TEXT_MAX + 1U);
    free(answer);
    if (!escaped_ok) {
        free(escaped); free(response);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    }
    (void)snprintf(response, escaped_size + 96U,
                   "{\"ok\":true,\"status\":%d,\"response\":\"%s\"}",
                   upstream_status, escaped);
    const esp_err_t sent = send_json(request, "200 OK", response);
    memset(escaped, 0, escaped_size);
    memset(response, 0, escaped_size + 96U);
    free(escaped);
    free(response);
    return sent;
}

typedef struct {
    httpd_req_t *request;
    bool started;
} tts_stream_context_t;

static esp_err_t tts_stream_start(void *opaque)
{
    tts_stream_context_t *context = (tts_stream_context_t *)opaque;
    safe_headers(context->request);
    (void)httpd_resp_set_type(context->request, "audio/wav");
    const esp_err_t result = httpd_resp_set_status(context->request, "200 OK");
    if (result == ESP_OK) context->started = true;
    return result;
}

static esp_err_t tts_stream_write(void *opaque, const uint8_t *data, size_t length)
{
    tts_stream_context_t *context = (tts_stream_context_t *)opaque;
    return httpd_resp_send_chunk(context->request, (const char *)data,
                                 (ssize_t)length);
}

static esp_err_t tts_test_request_post(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body(request, &body, &used)) return ESP_OK;
    char *prompt = (char *)malloc(YKV_TTS_TEST_PROMPT_MAX + 1U);
    if (prompt == NULL) {
        memset(body, 0, used);
        free(body);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool parsed_prompt = ykv_tts_test_parse_prompt(body, used, prompt,
                                                         YKV_TTS_TEST_PROMPT_MAX + 1U);
    memset(body, 0, used);
    free(body);
    if (!parsed_prompt) {
        memset(prompt, 0, YKV_TTS_TEST_PROMPT_MAX + 1U);
        free(prompt);
        return request_error(request, "400 Bad Request", "invalid_input", "input");
    }
    if (!wifi_mgmt_sta_connected()) {
        memset(prompt, 0, YKV_TTS_TEST_PROMPT_MAX + 1U);
        free(prompt);
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        memset(prompt, 0, YKV_TTS_TEST_PROMPT_MAX + 1U);
        free(prompt);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, config, NULL);
    const bool allow = current_allow_insecure();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_tts_test_config_valid(config, allow)) {
        memset(prompt, 0, YKV_TTS_TEST_PROMPT_MAX + 1U);
        ykv_llm_test_wipe(config);
        free(prompt); free(config);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    const int tts_fd = httpd_req_to_sockfd(request);
    if (tts_fd >= 0) {
        const int one = 1;
        (void)setsockopt(tts_fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    }
    tts_stream_context_t context = {.request = request, .started = false};
    int upstream_status = 0;
    const esp_err_t result = ykv_tts_test_stream(
        config, allow, prompt, &upstream_status,
        tts_stream_start, tts_stream_write, &context);
    memset(prompt, 0, YKV_TTS_TEST_PROMPT_MAX + 1U);
    ykv_llm_test_wipe(config);
    free(prompt);
    free(config);
    if (result != ESP_OK) {
        if (context.started) return ESP_FAIL;
        return send_upstream_error(request, upstream_status);
    }
    if (!context.started) return ESP_FAIL;
    return httpd_resp_send_chunk(request, NULL, 0);
}

typedef struct {
    httpd_req_t *request;
    unsigned timeouts;
    bool prefix_checked;
    size_t prefix_used;
    uint8_t prefix[12];
    bool invalid_wav;
} stt_request_read_t;

static bool stt_request_read(void *opaque, uint8_t *buffer, size_t capacity,
                             size_t *received)
{
    stt_request_read_t *ctx = (stt_request_read_t *)opaque;
    for (;;) {
        const int got = httpd_req_recv(ctx->request, (char *)buffer, capacity);
        if (got == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++ctx->timeouts > 3U) return false;
            continue;
        }
        if (got <= 0) return false;
        ctx->timeouts = 0U;
        if (!ctx->prefix_checked) {
            const size_t remaining = sizeof(ctx->prefix) - ctx->prefix_used;
            const size_t take = (size_t)got < remaining ? (size_t)got : remaining;
            memcpy(ctx->prefix + ctx->prefix_used, buffer, take);
            ctx->prefix_used += take;
            if (ctx->prefix_used == sizeof(ctx->prefix)) {
                ctx->prefix_checked = true;
                if (memcmp(ctx->prefix, "RIFF", 4U) != 0 ||
                    memcmp(ctx->prefix + 8U, "WAVE", 4U) != 0) {
                    ctx->invalid_wav = true;
                    return false;
                }
            }
        }
        *received = (size_t)got;
        return true;
    }
}

static esp_err_t stt_test_request_post(httpd_req_t *request)
{
    if (request->content_len <= 0) {
        return request_error(request, "411 Length Required", "body_required", "body");
    }
    if ((uint64_t)request->content_len < 44U) {
        return request_error(request, "400 Bad Request", "invalid_wav", "body");
    }
    if ((uint64_t)request->content_len > YKV_STT_TEST_MAX_WAV_BYTES) {
        return request_error(request, "413 Content Too Large", "too_large", "body");
    }
    char content_type[64];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", content_type,
                                    sizeof(content_type)) != ESP_OK ||
        !((strncmp(content_type, "audio/wav", 9U) == 0 &&
           (content_type[9] == '\0' || content_type[9] == ';' || content_type[9] == ' ')) ||
          (strncmp(content_type, "audio/x-wav", 11U) == 0 &&
           (content_type[11] == '\0' || content_type[11] == ';' || content_type[11] == ' ')))) {
        return request_error(request, "415 Unsupported Media Type", "wav_required", "Content-Type");
    }
    if (!wifi_mgmt_sta_connected()) {
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    char *text = (char *)malloc(APP_CONFIG_TEXT_MAX + 1U);
    if (config == NULL || text == NULL) {
        free(config);
        free(text);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, config, NULL);
    const bool allow = current_allow_insecure();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_stt_test_config_valid(config, allow)) {
        ykv_llm_test_wipe(config);
        free(config);
        free(text);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    stt_request_read_t ctx = {.request = request};
    int upstream_status = 0;
    const esp_err_t result = ykv_stt_test_transcribe(
        config, allow, (size_t)request->content_len, stt_request_read, &ctx,
        text, APP_CONFIG_TEXT_MAX + 1U, &upstream_status);
    ykv_llm_test_wipe(config);
    free(config);
    if (result != ESP_OK) {
        memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(text);
        if (ctx.invalid_wav) {
            return request_error(request, "400 Bad Request", "invalid_wav", "body");
        }
        return send_upstream_error(request, upstream_status);
    }
    const size_t text_length = strlen(text);
    const size_t escaped_size = text_length * 6U + 1U;
    char *escaped = (char *)malloc(escaped_size);
    char *response = (char *)malloc(escaped_size + 96U);
    if (escaped == NULL || response == NULL) {
        free(escaped);
        free(response);
        memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(text);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool escaped_ok = ykv_json_escape(text, escaped, escaped_size);
    memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
    free(text);
    if (!escaped_ok) {
        free(escaped);
        free(response);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    }
    (void)snprintf(response, escaped_size + 96U,
                   "{\"ok\":true,\"status\":%d,\"text\":\"%s\"}",
                   upstream_status, escaped);
    const esp_err_t sent = send_json(request, "200 OK", response);
    memset(escaped, 0, escaped_size);
    memset(response, 0, escaped_size + 96U);
    free(escaped);
    free(response);
    return sent;
}

/* Voice HAT STT capture: slot 0 only, 16 kHz PCM16 mono. The 192 KiB boot arena
 * is unavailable on this board, so a short recording is allocated per request.
 * Capture and transcription run in a worker task: the HTTP server task is
 * single-threaded, and blocking it for the recording plus the provider round
 * trip froze every other portal request (including the stop button). Start
 * returns immediately, stop ends the recording early, and the page polls the
 * status route until the transcript or an error is available. */
#define STT_RECORD_DEFAULT_MS 3000U
#define STT_RECORD_MIN_MS 1000U
#define STT_RECORD_STEP_MS 500U
#define STT_RECORD_BYTES_PER_MS 32U
#define STT_RECORD_MIN_SEND_BYTES 3200U
#define STT_RECORD_SLOT 0U
/* audio_product_capture_pcm() keeps a ~4.3 KiB raw block on its stack, so this
 * task needs at least as much headroom as the HTTP server task (12288) it
 * replaces for this flow; a smaller stack overflows into the adjacent heap. */
#define STT_RECORD_TASK_STACK 12288U

typedef enum {
    STT_RECORD_IDLE = 0,
    STT_RECORD_CAPTURING,
    STT_RECORD_TRANSCRIBING,
    STT_RECORD_DONE,
    STT_RECORD_FAILED,
} stt_record_state_t;

typedef struct {
    stt_record_state_t state;
    unsigned duration_ms;
    unsigned captured;
    int upstream_status;
    const char *error;
    char text[APP_CONFIG_TEXT_MAX + 1U];
} stt_record_status_t;

typedef struct {
    uint8_t *arena;
    unsigned duration_ms;
    bool allow_insecure;
    ykv_llm_test_config_t *config;
} stt_record_job_t;

typedef struct {
    const uint8_t *data;
    size_t length;
    size_t offset;
} stt_buffer_read_t;

static stt_record_status_t s_record;
static SemaphoreHandle_t s_record_lock;
static volatile bool s_record_stop;

static bool stt_buffer_read(void *opaque, uint8_t *buffer, size_t capacity,
                            size_t *received)
{
    stt_buffer_read_t *ctx = (stt_buffer_read_t *)opaque;
    if (ctx == NULL || buffer == NULL || received == NULL ||
        ctx->offset >= ctx->length) {
        return false;
    }
    size_t take = ctx->length - ctx->offset;
    if (take > capacity) take = capacity;
    memcpy(buffer, ctx->data + ctx->offset, take);
    ctx->offset += take;
    *received = take;
    return true;
}

/* Mirrors send_upstream_error() so the status JSON uses the same names. */
static const char *stt_upstream_error_name(int upstream_status)
{
    if (upstream_status >= 100 &&
        (upstream_status < 200 || upstream_status >= 300)) {
        return "upstream_status";
    }
    if (upstream_status >= 200 && upstream_status < 300) {
        return "invalid_response";
    }
    return "request_failed";
}

static void stt_record_worker(void *argument)
{
    stt_record_job_t *job = (stt_record_job_t *)argument;
    uint8_t *arena = job->arena;
    ykv_llm_test_config_t *config = job->config;
    const unsigned duration_ms = job->duration_ms;
    const bool allow = job->allow_insecure;
    const size_t pcm_bytes = (size_t)duration_ms * STT_RECORD_BYTES_PER_MS;
    free(job);

    size_t captured = 0U;
    const esp_err_t capture = audio_product_capture_pcm(
        arena + YKV_WAV_HEADER_BYTES, &captured, pcm_bytes, duration_ms,
        STT_RECORD_SLOT, &s_record_stop, NULL, NULL, NULL);
    /* Level telemetry only: peak and mean absolute sample amplitude show
     * whether the selected microphone slot carried signal at all. */
    const int16_t *pcm = (const int16_t *)(arena + YKV_WAV_HEADER_BYTES);
    int peak = 0;
    uint64_t magnitude = 0U;
    const size_t samples = captured / 2U;
    for (size_t i = 0U; i < samples; ++i) {
        const int value = pcm[i];
        const int absolute = value < 0 ? -value : value;
        if (absolute > peak) peak = absolute;
        magnitude += (uint64_t)absolute;
    }
    const char *error = NULL;
    if (capture != ESP_OK) {
        error = capture == ESP_ERR_INVALID_STATE ? "audio_unavailable"
                                                 : "capture_failed";
    } else if (captured < STT_RECORD_MIN_SEND_BYTES) {
        error = "too_short";
    }
    uart_bridge_logf("STT-REC: ms=%u captured=%u peak=%d mean=%lu result=%d",
                     duration_ms, (unsigned)captured, peak,
                     (unsigned long)(samples ? magnitude / samples : 0U),
                     (int)capture);

    int upstream_status = 0;
    char *text = (char *)malloc(APP_CONFIG_TEXT_MAX + 1U);
    if (error == NULL && text == NULL) error = "memory";
    if (error == NULL) {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        s_record.captured = (unsigned)captured;
        s_record.state = STT_RECORD_TRANSCRIBING;
        (void)xSemaphoreGive(s_record_lock);
        ykv_wav_write_header(arena, (uint32_t)captured);
        stt_buffer_read_t reader = {
            .data = arena,
            .length = captured + YKV_WAV_HEADER_BYTES,
            .offset = 0U,
        };
        const esp_err_t result = ykv_stt_test_transcribe(
            config, allow, reader.length, stt_buffer_read, &reader, text,
            APP_CONFIG_TEXT_MAX + 1U, &upstream_status);
        if (result != ESP_OK) {
            error = stt_upstream_error_name(upstream_status);
            uart_bridge_logf("STT-REC: upstream failed err=%d status=%d",
                             (int)result, upstream_status);
        }
    }
    memset(arena, 0, YKV_WAV_HEADER_BYTES + pcm_bytes);
    free(arena);
    ykv_llm_test_wipe(config);
    free(config);

    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_record.captured = (unsigned)captured;
    s_record.upstream_status = upstream_status;
    s_record.error = error;
    if (error == NULL) {
        const size_t length = strlen(text);
        memcpy(s_record.text, text, length + 1U);
        s_record.state = STT_RECORD_DONE;
    } else {
        s_record.text[0] = '\0';
        s_record.state = STT_RECORD_FAILED;
    }
    (void)xSemaphoreGive(s_record_lock);
    if (text != NULL) {
        memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(text);
    }
    vTaskDelete(NULL);
}

static esp_err_t stt_test_record_start_post(httpd_req_t *request)
{
    if (!wifi_mgmt_sta_connected()) {
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const stt_record_state_t state = s_record.state;
    (void)xSemaphoreGive(s_record_lock);
    if (state == STT_RECORD_CAPTURING || state == STT_RECORD_TRANSCRIBING) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, config, NULL);
    const bool allow = current_allow_insecure();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_stt_test_config_valid(config, allow)) {
        ykv_llm_test_wipe(config);
        free(config);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    /* Largest block on this board is ~110 KiB; shorten the recording instead of
     * failing when a 3 s buffer does not fit. */
    unsigned duration_ms = STT_RECORD_DEFAULT_MS;
    uint8_t *arena = NULL;
    while (duration_ms >= STT_RECORD_MIN_MS) {
        const size_t pcm = (size_t)duration_ms * STT_RECORD_BYTES_PER_MS;
        arena = (uint8_t *)malloc(YKV_WAV_HEADER_BYTES + pcm);
        if (arena != NULL) break;
        duration_ms -= STT_RECORD_STEP_MS;
    }
    if (arena == NULL) {
        ykv_llm_test_wipe(config);
        free(config);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    stt_record_job_t *job = (stt_record_job_t *)malloc(sizeof(*job));
    if (job == NULL) {
        free(arena);
        ykv_llm_test_wipe(config);
        free(config);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    job->arena = arena;
    job->duration_ms = duration_ms;
    job->allow_insecure = allow;
    job->config = config;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_record.state = STT_RECORD_CAPTURING;
    s_record.duration_ms = duration_ms;
    s_record.captured = 0U;
    s_record.upstream_status = 0;
    s_record.error = NULL;
    s_record.text[0] = '\0';
    s_record_stop = false;
    (void)xSemaphoreGive(s_record_lock);
    if (xTaskCreate(stt_record_worker, "stt_rec", STT_RECORD_TASK_STACK, job, 5,
                    NULL) != pdPASS) {
        free(job);
        free(arena);
        ykv_llm_test_wipe(config);
        free(config);
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        s_record.state = STT_RECORD_IDLE;
        (void)xSemaphoreGive(s_record_lock);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    char json[96];
    (void)snprintf(json, sizeof(json),
                   "{\"ok\":true,\"state\":\"capturing\",\"ms\":%u}", duration_ms);
    return send_json(request, "202 Accepted", json);
}

static esp_err_t stt_test_record_stop_post(httpd_req_t *request)
{
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const stt_record_state_t state = s_record.state;
    if (state == STT_RECORD_CAPTURING) s_record_stop = true;
    (void)xSemaphoreGive(s_record_lock);
    if (state != STT_RECORD_CAPTURING) {
        return send_json(request, "409 Conflict", "{\"error\":\"not_recording\"}");
    }
    return send_json(request, "202 Accepted", "{\"ok\":true,\"state\":\"stopping\"}");
}

static esp_err_t stt_test_record_status_get(httpd_req_t *request)
{
    char *text = (char *)malloc(APP_CONFIG_TEXT_MAX + 1U);
    if (text == NULL) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const stt_record_state_t state = s_record.state;
    const unsigned duration_ms = s_record.duration_ms;
    const unsigned captured = s_record.captured;
    const int upstream_status = s_record.upstream_status;
    const char *error = s_record.error;
    if (state == STT_RECORD_DONE) {
        const size_t length = strlen(s_record.text);
        memcpy(text, s_record.text, length + 1U);
    } else {
        text[0] = '\0';
    }
    (void)xSemaphoreGive(s_record_lock);
    if (state == STT_RECORD_DONE) {
        const size_t text_length = strlen(text);
        const size_t escaped_size = text_length * 6U + 1U;
        char *escaped = (char *)malloc(escaped_size);
        char *response = (char *)malloc(escaped_size + 160U);
        if (escaped == NULL || response == NULL) {
            free(escaped);
            free(response);
            memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
            free(text);
            return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
        }
        const bool escaped_ok = ykv_json_escape(text, escaped, escaped_size);
        memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
        free(text);
        if (!escaped_ok) {
            free(escaped);
            free(response);
            return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
        }
        (void)snprintf(response, escaped_size + 160U,
                       "{\"state\":\"done\",\"ok\":true,\"status\":%d,\"ms\":%u,\"text\":\"%s\"}",
                       upstream_status,
                       captured / STT_RECORD_BYTES_PER_MS, escaped);
        const esp_err_t sent = send_json(request, "200 OK", response);
        memset(escaped, 0, escaped_size);
        memset(response, 0, escaped_size + 160U);
        free(escaped);
        free(response);
        return sent;
    }
    memset(text, 0, APP_CONFIG_TEXT_MAX + 1U);
    free(text);
    char json[160];
    if (state == STT_RECORD_FAILED) {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"error\",\"ok\":false,\"error\":\"%s\",\"status\":%d,\"ms\":%u}",
                       error != NULL ? error : "request_failed", upstream_status,
                       duration_ms);
    } else {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"%s\",\"ok\":true,\"ms\":%u,\"captured\":%u}",
                       state == STT_RECORD_CAPTURING ? "capturing" :
                       state == STT_RECORD_TRANSCRIBING ? "transcribing" : "idle",
                       duration_ms, captured);
    }
    return send_json(request, "200 OK", json);
}

#define TTS_PLAY_MAX_BYTES (8U * 1024U * 1024U)
#define TTS_PLAY_RX_CHUNK 4096U
#define TTS_PLAY_RAW_RING_BYTES 98304U
/* Start playback only once the ring is effectively full (~1.0 s of 48 kHz mono
 * S16 source audio), so client start-up/slow start and a later retransmit
 * stall are both absorbed before the DMA is enabled. */
#define TTS_PLAY_PRIME_BYTES (TTS_PLAY_RAW_RING_BYTES - TTS_PLAY_RX_CHUNK)
#define TTS_PLAY_TASK_STACK 5120U

typedef struct {
    bool started;
    esp_err_t error;
} hw_playback_t;

typedef struct {
    ykv_wav_stream_t stream;
    uint8_t *decode;
    uint32_t total;
    hw_playback_t playback;
    StreamBufferHandle_t ring;
    SemaphoreHandle_t done;
    volatile bool stop;
    volatile bool failed;
    bool stream_ok;
    size_t samples;
} tts_play_ctx_t;

static bool hw_audio_sink(const uint8_t *data, size_t length, void *opaque)
{
    hw_playback_t *playback = (hw_playback_t *)opaque;
    if (!playback->started) {
        const esp_err_t started = audio_playback_start();
        if (started != ESP_OK) {
            playback->error = started;
            return false;
        }
        playback->started = true;
    }
    const esp_err_t result = audio_playback_write(data, length);
    if (result != ESP_OK) playback->error = result;
    return result == ESP_OK;
}

/* Decode/playback runs apart from the HTTP worker so socket receive windows
 * can be drained in multi-kilobyte chunks without being stalled by real-time
 * I2S pacing (which previously caused small-window TCP stalls and DMA gaps).
 * The 96 KiB raw ring holds ~1.0 s of 48 kHz mono S16 source audio, so a rare
 * half-second TCP retransmit stall does not reach the I2S DMA. */
static void tts_play_decode_task(void *argument)
{
    tts_play_ctx_t *ctx = (tts_play_ctx_t *)argument;
    uint8_t raw[2048];
    uint32_t consumed = 0U;
    const size_t prime = ctx->total < TTS_PLAY_PRIME_BYTES
                             ? (size_t)ctx->total : TTS_PLAY_PRIME_BYTES;
    while (!ctx->stop && xStreamBufferBytesAvailable(ctx->ring) < prime) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    while (!ctx->stop && consumed < ctx->total) {
        const size_t got = xStreamBufferReceive(ctx->ring, raw, sizeof(raw),
                                                pdMS_TO_TICKS(50));
        if (got == 0U) continue;
        consumed += (uint32_t)got;
        if (!ykv_wav_stream_feed(&ctx->stream, raw, got, hw_audio_sink,
                                 &ctx->playback)) {
            ctx->stream_ok = false;
            ctx->failed = true;
            break;
        }
        if (ctx->playback.error != ESP_OK) {
            ctx->stream_ok = false;
            ctx->failed = true;
            break;
        }
    }
    if (!ctx->stop && ctx->stream_ok && consumed == ctx->total) {
        if (!ykv_wav_stream_finish(&ctx->stream, hw_audio_sink, &ctx->playback,
                                   &ctx->samples)) {
            ctx->stream_ok = false;
            ctx->failed = true;
        }
    } else if (consumed != ctx->total) {
        ctx->stream_ok = false;
    }
    xSemaphoreGive(ctx->done);
    vTaskDelete(NULL);
}

static esp_err_t tts_test_play_post(httpd_req_t *request)
{
    if (!audio_is_ready()) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"audio_unavailable\"}");
    }
    if (request->content_len <= 0) {
        return request_error(request, "411 Length Required", "body_required", "body");
    }
    if ((uint64_t)request->content_len > TTS_PLAY_MAX_BYTES) {
        return request_error(request, "413 Content Too Large", "too_large", "body");
    }
    char content_type[64];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", content_type,
                                    sizeof(content_type)) != ESP_OK ||
        !((strncmp(content_type, "audio/wav", 9U) == 0 &&
           (content_type[9] == '\0' || content_type[9] == ';' || content_type[9] == ' ')) ||
          (strncmp(content_type, "audio/x-wav", 11U) == 0 &&
           (content_type[11] == '\0' || content_type[11] == ';' || content_type[11] == ' ')))) {
        return request_error(request, "415 Unsupported Media Type", "wav_required", "Content-Type");
    }
    uint8_t *rx = (uint8_t *)malloc(TTS_PLAY_RX_CHUNK);
    tts_play_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.decode = (uint8_t *)malloc(YKV_TTS_DECODE_BUFFER_BYTES);
    ctx.total = (uint32_t)request->content_len;
    ctx.playback.error = ESP_OK;
    ctx.stream_ok = true;
    ctx.ring = xStreamBufferCreate(TTS_PLAY_RAW_RING_BYTES, 1U);
    ctx.done = xSemaphoreCreateBinary();
    if (rx == NULL || ctx.decode == NULL || ctx.ring == NULL || ctx.done == NULL ||
        !ykv_wav_stream_init(&ctx.stream, ctx.total, ctx.decode,
                             YKV_TTS_DECODE_BUFFER_BYTES)) {
        free(rx); free(ctx.decode);
        if (ctx.ring != NULL) vStreamBufferDelete(ctx.ring);
        if (ctx.done != NULL) vSemaphoreDelete(ctx.done);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    /* Real-time pacer: preempts the HTTP worker while PCM is ready, then blocks
     * in the I2S write. A lower priority lets network bursts starve the DMA. */
    if (xTaskCreate(tts_play_decode_task, "ykv_ttsdec", TTS_PLAY_TASK_STACK, &ctx,
                    18, NULL) != pdPASS) {
        free(rx); free(ctx.decode);
        vStreamBufferDelete(ctx.ring);
        vSemaphoreDelete(ctx.done);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    wake_set_enabled(false);
    const size_t total = (size_t)request->content_len;
    size_t received = 0U;
    bool stream_ok = true;
    unsigned timeouts = 0U;
    while (received < total && stream_ok) {
        size_t want = total - received;
        if (want > TTS_PLAY_RX_CHUNK) want = TTS_PLAY_RX_CHUNK;
        const int got = httpd_req_recv(request, (char *)rx, want);
        if (got == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 3U) { stream_ok = false; break; }
            continue;
        }
        if (got <= 0) { stream_ok = false; break; }
        timeouts = 0U;
        received += (size_t)got;
        size_t sent = 0U;
        while (sent < (size_t)got) {
            if (ctx.failed) { stream_ok = false; break; }
            sent += xStreamBufferSend(ctx.ring, rx + sent, (size_t)got - sent,
                                      pdMS_TO_TICKS(100));
        }
    }
    if (received != total || !stream_ok) ctx.stop = true;
    (void)xSemaphoreTake(ctx.done, portMAX_DELAY);
    if (!ctx.stream_ok) stream_ok = false;
    esp_err_t finish_error = ESP_OK;
    if (ctx.playback.started) finish_error = audio_playback_finish();
    vStreamBufferDelete(ctx.ring);
    vSemaphoreDelete(ctx.done);
    free(rx);
    free(ctx.decode);
    if (received != total) {
        return send_json(request, "400 Bad Request", "{\"error\":\"transfer_failed\"}");
    }
    if (ctx.playback.error != ESP_OK) {
        return send_json(request, "500 Internal Server Error", "{\"error\":\"audio_failed\"}");
    }
    if (!stream_ok) {
        return send_json(request, "400 Bad Request", "{\"error\":\"invalid_wav\"}");
    }
    if (finish_error != ESP_OK) {
        return send_json(request, "500 Internal Server Error", "{\"error\":\"audio_failed\"}");
    }
    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"bytes\":%lu,\"samples\":%lu}",
                   (unsigned long)received, (unsigned long)ctx.samples);
    return send_json(request, "200 OK", response);
}

static esp_err_t not_found(httpd_req_t *request)
{
    return send_json(request, "404 Not Found", "{\"error\":\"not_found\"}");
}

static esp_err_t captive_redirect(httpd_req_t *request)
{
    safe_headers(request);
    (void)httpd_resp_set_hdr(request, "Location", ykv_captive_redirect_url());
    (void)httpd_resp_set_status(request, "302 Found");
    return httpd_resp_send(request, NULL, 0);
}

/* Captive probe paths and unknown browser GETs go to the portal; unknown API
 * paths stay JSON 404 so clients never receive HTML. */
static esp_err_t fallback_get(httpd_req_t *request)
{
    if (ykv_captive_probe_path(request->uri)) return captive_redirect(request);
    if (strncmp(request->uri, "/api/", 5U) == 0 || strcmp(request->uri, "/api") == 0) {
        return not_found(request);
    }
    return captive_redirect(request);
}

static esp_err_t portal_error(httpd_req_t *request, httpd_err_code_t error)
{
    (void)request_error(request, error == HTTPD_413_CONTENT_TOO_LARGE
                                    ? "413 Content Too Large" : "400 Bad Request",
                        "transport", "body");
    return ESP_FAIL;
}

esp_err_t portal_server_start(const ykv_app_config_t *initial,
                              uint32_t initial_generation,
                              const portal_callbacks_t *callbacks)
{
    if (s_server != NULL || initial == NULL || callbacks == NULL) return ESP_ERR_INVALID_ARG;
    s_config = (ykv_app_config_t *)malloc(sizeof(*s_config));
    s_lock = xSemaphoreCreateMutex();
    s_record_lock = xSemaphoreCreateMutex();
    if (s_config == NULL || s_lock == NULL || s_record_lock == NULL) {
        free(s_config); s_config = NULL;
        if (s_lock != NULL) vSemaphoreDelete(s_lock);
        s_lock = NULL;
        if (s_record_lock != NULL) vSemaphoreDelete(s_record_lock);
        s_record_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    memcpy(s_config, initial, sizeof(*s_config));
    s_callbacks = *callbacks;
    s_generation = initial_generation;
    httpd_config_t configuration = HTTPD_DEFAULT_CONFIG();
    configuration.max_uri_handlers = 28U;
    /* Reserve lwIP sockets for the LLM/TTS outbound HTTP clients; the default
     * 7 server sessions can exhaust CONFIG_LWIP_MAX_SOCKETS=10. */
    configuration.max_open_sockets = 4U;
    /* The LLM/TTS test-panel proxies perform HTTPS from the HTTP worker task. */
    configuration.stack_size = 12288U;
    /* Required for the wildcard captive-probe fallback route to match; the
     * default matcher is exact-string only and returns 404 for probe paths. */
    configuration.uri_match_fn = httpd_uri_match_wildcard;
    configuration.lru_purge_enable = true;
    configuration.recv_wait_timeout = 15;
    configuration.send_wait_timeout = 15;
    if (httpd_start(&s_server, &configuration) != ESP_OK) goto fail;
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root_get},
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_get},
        {.uri = "/api/config", .method = HTTP_GET, .handler = config_get},
        {.uri = "/api/config", .method = HTTP_POST, .handler = config_post},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post},
        {.uri = "/api/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_get},
        {.uri = "/api/diagnostics", .method = HTTP_GET, .handler = diagnostics_get},
        {.uri = "/api/turn", .method = HTTP_POST, .handler = turn_post},
        {.uri = "/api/llm-test/config", .method = HTTP_GET, .handler = llm_test_config_get},
        {.uri = "/api/llm-test/config", .method = HTTP_POST, .handler = llm_test_config_post},
        {.uri = "/api/llm-test/config", .method = HTTP_DELETE, .handler = llm_test_config_delete},
        {.uri = "/api/llm-test/request", .method = HTTP_POST, .handler = llm_test_request_post},
        {.uri = "/api/tts-test/config", .method = HTTP_GET, .handler = tts_test_config_get},
        {.uri = "/api/tts-test/config", .method = HTTP_POST, .handler = tts_test_config_post},
        {.uri = "/api/tts-test/config", .method = HTTP_DELETE, .handler = tts_test_config_delete},
        {.uri = "/api/tts-test/request", .method = HTTP_POST, .handler = tts_test_request_post},
        {.uri = "/api/tts-test/play", .method = HTTP_POST, .handler = tts_test_play_post},
        {.uri = "/api/stt-test/config", .method = HTTP_GET, .handler = stt_test_config_get},
        {.uri = "/api/stt-test/config", .method = HTTP_POST, .handler = stt_test_config_post},
        {.uri = "/api/stt-test/config", .method = HTTP_DELETE, .handler = stt_test_config_delete},
        {.uri = "/api/stt-test/request", .method = HTTP_POST, .handler = stt_test_request_post},
        {.uri = "/api/stt-test/record/start", .method = HTTP_POST,
         .handler = stt_test_record_start_post},
        {.uri = "/api/stt-test/record/stop", .method = HTTP_POST,
         .handler = stt_test_record_stop_post},
        {.uri = "/api/stt-test/record/status", .method = HTTP_GET,
         .handler = stt_test_record_status_get},
        {.uri = "/*", .method = HTTP_GET, .handler = fallback_get},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        if (httpd_register_uri_handler(s_server, &routes[i]) != ESP_OK) goto fail;
    }
    for (int code = 0; code < HTTPD_ERR_CODE_MAX; ++code) {
        if (httpd_register_err_handler(s_server, (httpd_err_code_t)code, portal_error) != ESP_OK) {
            goto fail;
        }
    }
    return ESP_OK;
fail:
    if (s_server != NULL) { (void)httpd_stop(s_server); s_server = NULL; }
    if (s_lock != NULL) { vSemaphoreDelete(s_lock); s_lock = NULL; }
    if (s_record_lock != NULL) { vSemaphoreDelete(s_record_lock); s_record_lock = NULL; }
    if (s_config != NULL) { memset(s_config, 0, sizeof(*s_config)); free(s_config); s_config = NULL; }
    return ESP_FAIL;
}

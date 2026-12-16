#include "portal_server.h"
#include "wifi_mgmt.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t portal_html_start[] __asm("_binary_portal_html_start");
extern const uint8_t portal_html_end[] __asm("_binary_portal_html_end");

static httpd_handle_t s_server;
static ykv_app_config_t *s_config;
static portal_callbacks_t s_callbacks;
static SemaphoreHandle_t s_lock;
static uint32_t s_generation;

static const char CONTENT_SECURITY_POLICY[] =
    "default-src 'none'; style-src 'unsafe-inline'; "
    "script-src 'unsafe-inline'; connect-src 'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'";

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
    if (s_config == NULL || s_lock == NULL) {
        free(s_config); s_config = NULL;
        if (s_lock != NULL) vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    memcpy(s_config, initial, sizeof(*s_config));
    s_callbacks = *callbacks;
    s_generation = initial_generation;
    httpd_config_t configuration = HTTPD_DEFAULT_CONFIG();
    configuration.max_uri_handlers = 12U;
    configuration.stack_size = 8192U;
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
    if (s_config != NULL) { memset(s_config, 0, sizeof(*s_config)); free(s_config); s_config = NULL; }
    return ESP_FAIL;
}

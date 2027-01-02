#include "portal_server.h"
#include "audio.h"
#include "audio_afe.h"
#include "audio_thinking.h"
#include "airplay.h"
#include "status_led.h"
#include "json_protocol.h"
#include "llm_client.h"
#include "llm_test_config.h"
#include "llm_test_store.h"
#include "log_ring.h"
#include "memory_plan.h"
#include "stt_budget.h"
#include "turn.h"
#include "uart_bridge.h"
#include "ota_support.h"
#include "wake.h"
#include "wav.h"
#include "wifi_mgmt.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include <errno.h>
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
static volatile bool s_allow_insecure;

/* Portal-owned exclusive state is declared here because the backup/restore
 * handlers appear before the STT record state. Definitions live beside the
 * record state later in this file. */
static bool portal_exclusive_begin(void);
static void portal_exclusive_release(void);
static volatile bool s_restart_pending_published;
static bool portal_ota_restart_requested(void);
static void stt_test_ready_refresh(bool allow_insecure_http);

/* AirPlay (RAOP) receiver coordination. The AirPlay task calls
 * portal_airplay_prepare() on every ANNOUNCE so an active voice turn is
 * interrupted; the main loop runs AirPlay-time wake capture and pauses/resumes
 * AirPlay playback around a wake-word command. */
static volatile bool s_turn_abort;
static volatile bool s_airplay_pause_next;
static void portal_airplay_abort_turn(void);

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
    char *json = (char *)memory_plan_alloc(APP_CONFIG_POST_MAX,
                                             MEMORY_PLAN_PSRAM_PREFERRED);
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

/* Overwrite plaintext backup/restore bodies and secret copies before freeing;
 * plaintext is an accepted at-rest risk but no longer retained in RAM. */
static void secure_zero(void *memory, size_t length)
{
    if (memory == NULL) return;
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (length-- > 0U) *p++ = 0U;
}

static esp_err_t backup_stream_begin(httpd_req_t *request)
{
    safe_headers(request);
    (void)httpd_resp_set_type(request, "application/json");
    /* This is the explicit plaintext local backup route; stop browsers or
     * intermediary caches from reusing the response and offer it as a file. */
    (void)httpd_resp_set_hdr(request, "Pragma", "no-cache");
    (void)httpd_resp_set_hdr(request, "Content-Disposition",
                             "attachment; filename=\"yankivo-backup.json\"");
    return httpd_resp_set_status(request, "200 OK");
}

static esp_err_t backup_stream_chunk(httpd_req_t *request, const char *text,
                                     size_t length)
{
    return httpd_resp_send_chunk(request, text, (ssize_t)length);
}

static esp_err_t backup_stream_end(httpd_req_t *request)
{
    return httpd_resp_send_chunk(request, NULL, 0);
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
static bool read_json_body_max(httpd_req_t *request, size_t maximum,
                               char **body_out, size_t *used_out)
{
    if (request->content_len == 0U) {
        (void)request_error(request, "411 Length Required", "body_required", "body");
        return false;
    }
    if ((uint64_t)request->content_len > (uint64_t)maximum) {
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
    char *body = (char *)memory_plan_alloc(request->content_len + 1U,
                                              MEMORY_PLAN_PSRAM_PREFERRED);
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
    body[used] = '\0';
    *body_out = body;
    *used_out = used;
    return true;
}

static bool read_json_body(httpd_req_t *request, char **body_out, size_t *used_out)
{
    return read_json_body_max(request, APP_CONFIG_POST_MAX, body_out, used_out);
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
        s_allow_insecure = s_config->network.allow_insecure_http;
        s_restart_pending_published = true;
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
 * not just the public snapshot: two HTTP writers cannot reuse a generation.
 * The portal exclusive claim also stops wake-triggered recording before the
 * deferred restart applies the saved configuration. */
static esp_err_t config_post(httpd_req_t *request)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!portal_exclusive_begin()) {
        const bool pipeline = portal_pipeline_busy();
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "409 Conflict",
                         pipeline ? "{\"error\":\"busy\"}"
                                  : "{\"error\":\"turn_busy\"}");
    }
    const esp_err_t result = config_post_impl(request);
    portal_exclusive_release();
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
    if (!portal_exclusive_begin()) {
        const bool pipeline = portal_pipeline_busy();
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "409 Conflict",
                         pipeline ? "{\"error\":\"busy\"}"
                                  : "{\"error\":\"turn_busy\"}");
    }
    const esp_err_t result = wifi_post_impl(request);
    portal_exclusive_release();
    (void)xSemaphoreGive(s_lock);
    return result;
}

static const char *const kTestStoreKeys[3] = {
    YKV_LLM_TEST_STORE_KEY, YKV_TTS_TEST_STORE_KEY, YKV_STT_TEST_STORE_KEY,
};
static const char *const kBackupTestLabels[3] = {
    "llmtest", "ttstest", "stttest",
};

static bool backup_validate_test_slice(int index, const char *json,
                                       size_t length,
                                       ykv_config_input_error_t *error)
{
    if (json == NULL || length == 0U) return true;
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = NULL;
        }
        return false;
    }
    ykv_llm_test_defaults(config);
    ykv_config_input_error_t input_error = {0};
    ykv_config_input_status_t parsed = ykv_llm_test_apply_stored_json(
        config, json, length, true, config, &input_error);
    if (parsed == YKV_CONFIG_INPUT_OK) {
        const bool valid = index == 0 ? ykv_llm_test_config_valid(config, true)
                          : index == 1 ? ykv_tts_test_config_valid(config, true)
                                       : ykv_stt_test_config_valid(config, true);
        if (!valid) {
            parsed = YKV_CONFIG_INPUT_INCOMPLETE;
            input_error.status = parsed;
            input_error.field = "config";
        }
    }
    ykv_llm_test_wipe(config);
    free(config);
    if (parsed != YKV_CONFIG_INPUT_OK) {
        if (error != NULL) {
            error->status = input_error.status != YKV_CONFIG_INPUT_OK
                                ? input_error.status : parsed;
            error->field = kBackupTestLabels[index];
        }
        return false;
    }
    return true;
}

static bool backup_store_test_slice(int index, const char *json,
                                    size_t length, const char **store_error)
{
    if (json == NULL || length == 0U) {
        return ykv_llm_test_store_clear_key(kTestStoreKeys[index], store_error) ==
               YKV_LLM_TEST_STORE_OK;
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        if (store_error != NULL) *store_error = "memory";
        return false;
    }
    ykv_llm_test_defaults(config);
    ykv_config_input_error_t input_error = {0};
    const bool parsed = ykv_llm_test_apply_stored_json(
        config, json, length, true, config, &input_error) == YKV_CONFIG_INPUT_OK;
    bool saved = false;
    if (parsed) {
        saved = ykv_llm_test_store_save_key(kTestStoreKeys[index], config,
                                            store_error) == YKV_LLM_TEST_STORE_OK;
    } else if (store_error != NULL) {
        *store_error = "invalid";
    }
    ykv_llm_test_wipe(config);
    free(config);
    return saved;
}

typedef struct {
    char *data;
    size_t length;
    bool existed;
} backup_snapshot_t;

static bool backup_restore_snapshots(const backup_snapshot_t snapshots[3],
                                     const char **store_error)
{
    bool ok = true;
    for (int i = 0; i < 3; ++i) {
        const char *ignored = NULL;
        if (snapshots[i].existed) {
            if (snapshots[i].data == NULL ||
                ykv_llm_test_store_write_raw(kTestStoreKeys[i],
                                             snapshots[i].data,
                                             snapshots[i].length,
                                             &ignored) != YKV_LLM_TEST_STORE_OK) {
                ok = false;
            }
        } else if (ykv_llm_test_store_clear_key(kTestStoreKeys[i],
                                                &ignored) !=
                   YKV_LLM_TEST_STORE_OK) {
            ok = false;
        }
    }
    if (!ok && store_error != NULL) *store_error = "rollback_failed";
    return ok;
}

/* Serialize the combined plaintext backup directly into chunked HTTP output.
 * Only one inner record (at most 24 KiB plus its config working copy) is
 * resident at a time, so a full three-record backup stays inside the board's
 * largest free heap block. All records are validated before the first chunk is
 * sent so a failure still yields a JSON error response. */
static bool backup_get_validate_test(int index, size_t *json_size_out)
{
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) return false;
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(kTestStoreKeys[index], config, NULL);
    bool valid = loaded == YKV_LLM_TEST_STORE_NOT_FOUND;
    if (loaded == YKV_LLM_TEST_STORE_OK) {
        valid = index == 0 ? ykv_llm_test_config_valid(config, true)
              : index == 1 ? ykv_tts_test_config_valid(config, true)
                           : ykv_stt_test_config_valid(config, true);
    }
    size_t size = 0U;
    if (valid && loaded == YKV_LLM_TEST_STORE_OK) {
        size = ykv_llm_test_json_size(config, false);
        if (size == 0U) valid = false;
    }
    ykv_llm_test_wipe(config);
    free(config);
    if (valid && json_size_out != NULL) *json_size_out = size;
    return valid;
}

static esp_err_t backup_get(httpd_req_t *request)
{
    if (request->content_len != 0U) {
        return request_error(request, "400 Bad Request", "body_not_accepted",
                             "body");
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!portal_exclusive_begin()) {
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "409 Conflict",
                         portal_pipeline_busy()
                             ? "{\"error\":\"busy\"}"
                             : "{\"error\":\"turn_busy\"}");
    }
    ykv_app_config_t *copy = (ykv_app_config_t *)malloc(sizeof(*copy));
    if (copy == NULL) {
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "503 Service Unavailable",
                         "{\"error\":\"memory\"}");
    }
    memcpy(copy, s_config, sizeof(*copy));
    const bool ready = ykv_app_config_wifi_ready(copy);
    const bool complete = ready && ykv_app_config_complete(copy, NULL, 0U);
    char failed_reason[32] = "serialization";
    const char *failed_field = NULL;
    char *appcfg = NULL;
    size_t appcfg_size = 0U;
    bool ok = true;
    if (!ready) {
        ok = false;
        (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                       "not_configured");
        failed_field = "appcfg";
    }
    if (ok) {
        appcfg_size = ykv_app_config_backup_json_size(copy, complete);
        appcfg = appcfg_size != 0U
            ? (char *)memory_plan_alloc(appcfg_size, MEMORY_PLAN_PSRAM_PREFERRED)
            : NULL;
        if (appcfg == NULL) {
            ok = false;
            (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                           appcfg_size == 0U ? "serialization" : "memory");
            failed_field = "appcfg";
        } else if (!ykv_app_config_backup_json(copy, complete, appcfg,
                                               appcfg_size)) {
            ok = false;
            failed_field = "appcfg";
        }
    }
    for (int i = 0; ok && i < 3; ++i) {
        if (!backup_get_validate_test(i, NULL)) {
            ok = false;
            (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                           "store_bad_schema");
            failed_field = kBackupTestLabels[i];
        }
    }
    secure_zero(copy, sizeof(*copy));
    free(copy);
    if (!ok) {
        if (appcfg != NULL) {
            secure_zero(appcfg, appcfg_size);
            free(appcfg);
        }
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        if (strcmp(failed_reason, "not_configured") == 0) {
            return request_error(request, "409 Conflict", failed_reason,
                                 failed_field);
        }
        if (strcmp(failed_reason, "memory") == 0) {
            return send_json(request, "503 Service Unavailable",
                             "{\"error\":\"memory\"}");
        }
        return request_error(request, "503 Service Unavailable",
                             failed_reason, failed_field);
    }

    /* Headers are only started once all validation has succeeded. */
    esp_err_t sent = backup_stream_begin(request);
    if (sent == ESP_OK) {
        sent = backup_stream_chunk(request, "{\"schema\":4,\"appcfg\":",
                                   sizeof("{\"schema\":4,\"appcfg\":") - 1U);
    }
    if (sent == ESP_OK) {
        sent = backup_stream_chunk(request, appcfg, strlen(appcfg));
    }
    if (appcfg != NULL) {
        secure_zero(appcfg, appcfg_size);
        free(appcfg);
        appcfg = NULL;
    }
    for (int i = 0; sent == ESP_OK && i < 3; ++i) {
        ykv_llm_test_config_t *config =
            (ykv_llm_test_config_t *)malloc(sizeof(*config));
        char *json = NULL;
        if (config == NULL) {
            sent = ESP_FAIL;
            break;
        }
        ykv_llm_test_defaults(config);
        const ykv_llm_test_store_status_t loaded =
            ykv_llm_test_store_load_key(kTestStoreKeys[i], config, NULL);
        bool present = false;
        if (loaded == YKV_LLM_TEST_STORE_OK) {
            const size_t size = ykv_llm_test_json_size(config, false);
            json = size != 0U ? (char *)malloc(size) : NULL;
            if (json == NULL) {
                sent = ESP_FAIL;
            } else if (!ykv_llm_test_encode_json(config, json, size)) {
                secure_zero(json, size);
                free(json);
                json = NULL;
                sent = ESP_FAIL;
            } else {
                present = true;
            }
        }
        ykv_llm_test_wipe(config);
        free(config);
        if (sent != ESP_OK) break;
        char prefix[32];
        const int prefix_length = snprintf(prefix, sizeof(prefix), ",\"%s\":",
                                           kBackupTestLabels[i]);
        if (prefix_length <= 0 || (size_t)prefix_length >= sizeof(prefix)) {
            sent = ESP_FAIL;
        }
        if (sent == ESP_OK) {
            sent = backup_stream_chunk(request, prefix,
                                       (size_t)prefix_length);
        }
        if (sent == ESP_OK) {
            if (present) {
                sent = backup_stream_chunk(request, json, strlen(json));
            } else {
                sent = backup_stream_chunk(request, "null", 4U);
            }
        }
        if (json != NULL) {
            secure_zero(json, strlen(json));
            free(json);
        }
    }
    if (sent == ESP_OK) {
        sent = backup_stream_chunk(request, "}", 1U);
    }
    if (sent == ESP_OK) sent = backup_stream_end(request);
    portal_exclusive_release();
    (void)xSemaphoreGive(s_lock);
    return sent;
}

static esp_err_t backup_restore_post(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body_max(request, YKV_BACKUP_JSON_MAX, &body, &used)) {
        return ESP_OK;
    }
    ykv_backup_document_t document;
    memset(&document, 0, sizeof(document));
    ykv_config_input_error_t error = {0};
    if (!ykv_backup_parse_json(body, used, &document, &error)) {
        char status_text[40];
        const ykv_config_input_status_t status =
            error.status != YKV_CONFIG_INPUT_OK ? error.status
                                                : YKV_CONFIG_INPUT_JSON;
        (void)snprintf(status_text, sizeof(status_text),
                       "%d Invalid Configuration",
                       status == YKV_CONFIG_INPUT_TOO_LARGE ? 413 : 400);
        const esp_err_t result = request_error(
            request, status_text, ykv_config_input_status_name(status),
            error.field);
        secure_zero(body, used + 1U);
        free(body);
        return result;
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!portal_exclusive_begin()) {
        const bool pipeline = portal_pipeline_busy();
        (void)xSemaphoreGive(s_lock);
        secure_zero(body, used + 1U);
        free(body);
        return send_json(request, "409 Conflict",
                         pipeline ? "{\"error\":\"busy\"}"
                                  : "{\"error\":\"turn_busy\"}");
    }
    ykv_app_config_t *candidate =
        (ykv_app_config_t *)malloc(sizeof(*candidate));
    backup_snapshot_t snapshots[3];
    memset(snapshots, 0, sizeof(snapshots));
    if (candidate == NULL) {
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        secure_zero(body, used + 1U);
        free(body);
        return send_json(request, "503 Service Unavailable",
                         "{\"error\":\"memory\"}");
    }
    ykv_config_input_status_t failed_status = YKV_CONFIG_INPUT_OK;
    const char *failed_field = NULL;
    char failed_reason[40] = "";
    const char *http_status = NULL;

    failed_status = ykv_app_config_apply_backup_json(
        s_config, document.appcfg, document.appcfg_length, candidate, &error);
    if (failed_status != YKV_CONFIG_INPUT_OK) {
        failed_field = error.field;
        goto failed;
    }
    for (int i = 0; i < 3; ++i) {
        const char *slice = i == 0 ? document.llmtest
                          : i == 1 ? document.ttstest : document.stttest;
        const size_t length = i == 0 ? document.llmtest_length
                             : i == 1 ? document.ttstest_length
                                      : document.stttest_length;
        if (!backup_validate_test_slice(i, slice, length, &error)) {
            failed_status = error.status != YKV_CONFIG_INPUT_OK
                                ? error.status : YKV_CONFIG_INPUT_JSON;
            failed_field = error.field != NULL ? error.field
                                               : kBackupTestLabels[i];
            goto failed;
        }
    }
    for (int i = 0; i < 3; ++i) {
        const char *store_error = NULL;
        const ykv_llm_test_store_status_t read =
            ykv_llm_test_store_read_raw(kTestStoreKeys[i],
                                        &snapshots[i].data,
                                        &snapshots[i].length, &store_error);
        if (read == YKV_LLM_TEST_STORE_OK) {
            snapshots[i].existed = true;
        } else if (read == YKV_LLM_TEST_STORE_NOT_FOUND) {
            snapshots[i].existed = false;
        } else {
            (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                           store_error != NULL ? store_error : "store_read");
            http_status = "503 Service Unavailable";
            failed_field = kBackupTestLabels[i];
            goto failed;
        }
    }
    {
        const char *store_error = NULL;
        bool written = true;
        for (int i = 0; i < 3; ++i) {
            const char *slice = i == 0 ? document.llmtest
                              : i == 1 ? document.ttstest : document.stttest;
            const size_t length = i == 0 ? document.llmtest_length
                                 : i == 1 ? document.ttstest_length
                                          : document.stttest_length;
            if (!backup_store_test_slice(i, slice, length, &store_error)) {
                written = false;
                break;
            }
        }
        if (!written) {
            const char *rollback_error = NULL;
            (void)backup_restore_snapshots(snapshots, &rollback_error);
            (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                           rollback_error != NULL ? rollback_error
                                : (store_error != NULL ? store_error
                                                       : "store_write"));
            http_status = "503 Service Unavailable";
            failed_field = NULL;
            goto failed;
        }
    }
    {
        char publish_error[80] = "persistence_failed";
        uint32_t generation = 0U;
        const esp_err_t saved = s_callbacks.publish != NULL
            ? s_callbacks.publish(candidate, publish_error,
                                  sizeof(publish_error), &generation)
            : ESP_ERR_NOT_SUPPORTED;
        if (saved != ESP_OK) {
            const char *rollback_error = NULL;
            (void)backup_restore_snapshots(snapshots, &rollback_error);
            if (saved == ESP_ERR_INVALID_STATE) {
                (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                               "turn_busy");
                http_status = "409 Conflict";
            } else {
                (void)snprintf(failed_reason, sizeof(failed_reason), "%s",
                               rollback_error != NULL ? rollback_error
                                                      : publish_error);
                http_status = "503 Service Unavailable";
            }
            failed_field = NULL;
            goto failed;
        }
        memcpy(s_config, candidate, sizeof(*s_config));
        s_generation = generation;
        s_allow_insecure = s_config->network.allow_insecure_http;
        s_restart_pending_published = true;
        char response[160];
        (void)snprintf(response, sizeof(response),
                       "{\"restored\":true,\"generation\":%lu,"
                       "\"wifi_ready\":%s,\"complete\":%s,\"restart\":true}",
                       (unsigned long)generation,
                       ykv_app_config_wifi_ready(candidate) ? "true" : "false",
                       ykv_app_config_complete(candidate, NULL, 0U)
                           ? "true" : "false");
        secure_zero(candidate, sizeof(*candidate));
        free(candidate);
        for (int i = 0; i < 3; ++i) {
            if (snapshots[i].data != NULL) {
                secure_zero(snapshots[i].data, snapshots[i].length + 1U);
                free(snapshots[i].data);
            }
        }
        secure_zero(body, used + 1U);
        free(body);
        /* A successful publish consumes the turn claim; the deferred restart
         * ends this process, so the release is a no-op here. */
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "200 OK", response);
    }
failed:
    {
        esp_err_t result;
        if (http_status == NULL) {
            char status_text[40];
            (void)snprintf(status_text, sizeof(status_text),
                           "%d Invalid Configuration",
                           failed_status == YKV_CONFIG_INPUT_TOO_LARGE
                               ? 413 : 400);
            result = request_error(
                request, status_text,
                ykv_config_input_status_name(failed_status), failed_field);
        } else if (failed_field != NULL && strcmp(http_status, "503 Service Unavailable") == 0) {
            result = request_error(request, http_status, failed_reason,
                                   failed_field);
        } else {
            char body_json[96];
            (void)snprintf(body_json, sizeof(body_json),
                           "{\"error\":\"%s\"}", failed_reason);
            result = send_json(request, http_status, body_json);
        }
        secure_zero(candidate, sizeof(*candidate));
        free(candidate);
        for (int i = 0; i < 3; ++i) {
            if (snapshots[i].data != NULL) {
                secure_zero(snapshots[i].data, snapshots[i].length + 1U);
                free(snapshots[i].data);
            }
        }
        secure_zero(body, used + 1U);
        free(body);
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        return result;
    }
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
    char *json = (char *)memory_plan_alloc(capacity,
                                             MEMORY_PLAN_PSRAM_PREFERRED);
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

static esp_err_t logs_get(httpd_req_t *request)
{
    char query[48];
    uint64_t cursor = 0U;
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        char value[24];
        if (httpd_query_key_value(query, "since", value, sizeof(value)) == ESP_OK) {
            cursor = strtoull(value, NULL, 10);
        }
    }
    /* Response is a JSON object with one escaped "lines" string and the next
     * cursor, streamed in small chunks against one fixed stack buffer. */
    char out[768];
    size_t used = (size_t)snprintf(out, sizeof(out),
                                   "{\"total\":%llu,\"lines\":\"",
                                   (unsigned long long)log_ring_total_seq());
    safe_headers(request);
    (void)httpd_resp_set_type(request, "application/json");
    (void)httpd_resp_set_status(request, "200 OK");
    bool truncated = false;
    for (;;) {
        char raw[512];
        bool tr = false;
        const size_t got = log_ring_read_since(&cursor, raw, sizeof(raw), &tr);
        if (tr) truncated = true;
        if (got == 0U) break;
        size_t pos = 0U;
        while (pos < got) {
            if (used + 12U >= sizeof(out)) {
                if (httpd_resp_send_chunk(request, out, (ssize_t)used) != ESP_OK) {
                    return ESP_FAIL;
                }
                used = 0U;
            }
            const unsigned char c = (unsigned char)raw[pos++];
            if (c == '"' || c == '\\') {
                out[used++] = '\\';
                out[used++] = (char)c;
            } else if (c == '\n') {
                out[used++] = '\\';
                out[used++] = 'n';
            } else if (c < 0x20U || c == 0x7fU) {
                out[used++] = ' ';
            } else {
                out[used++] = (char)c;
            }
        }
    }
    used += (size_t)snprintf(out + used, sizeof(out) - used,
                             "\",\"cursor\":%llu,\"truncated\":%s}",
                             (unsigned long long)cursor,
                             truncated ? "true" : "false");
    const esp_err_t sent = httpd_resp_send_chunk(request, out, (ssize_t)used);
    if (sent != ESP_OK) return sent;
    return httpd_resp_send_chunk(request, NULL, 0);
}

/* Long-poll style tail: returns one JSON batch (new lines since `since`) and
 * never holds the audio logging path; the panel stops calling when closed. */
static esp_err_t logs_stream_get(httpd_req_t *request)
{
    return logs_get(request);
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
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t ota_state = ESP_OTA_IMG_UNDEFINED;
    if (running != NULL) (void)esp_ota_get_state_partition(running, &ota_state);
    airplay_status_t airplay;
    airplay_status(&airplay);
    const ykv_provision_airplay_diag_t airplay_diag = {
        .receiver_state = airplay_media_state_name(),
        .media_state = airplay_media_state_name(),
        .error_code = airplay.error_code,
        .error_detail = airplay.error_detail,
        .device_name = airplay.device_name,
        .device_id = airplay.device_id,
        .tcp_ready = airplay.tcp_ready,
        .active = airplay.active,
        .parked = airplay.parked,
        .encrypted = airplay.encrypted,
        .connections = airplay.connections,
    };
    memory_plan_stats_t memory;
    memory_plan_stats(&memory);
    const ykv_provision_memory_diag_t memory_diag = {
        .internal_free = memory.internal_free,
        .internal_largest = memory.internal_largest,
        .psram_free = memory.psram_free,
        .psram_largest = memory.psram_largest,
        .total_free = memory.total_free,
    };
    ykv_wifi_link_info_t link_info;
    (void)wifi_mgmt_sta_link(&link_info);
    char link_bssid[24] = "";
    if (link_info.valid) {
        (void)snprintf(link_bssid, sizeof(link_bssid),
                       "%02x:%02x:%02x:%02x:%02x:%02x",
                       link_info.bssid[0], link_info.bssid[1], link_info.bssid[2],
                       link_info.bssid[3], link_info.bssid[4], link_info.bssid[5]);
    }
    const ykv_provision_wifi_link_diag_t link_diag = {
        .valid = link_info.valid,
        .bssid = link_bssid,
        .channel = link_info.channel,
        .rssi = link_info.rssi,
        .phy = link_info.phy_mode,
        .bandwidth_mhz = link_info.bandwidth_mhz,
        .aid = link_info.aid,
        .connects = link_info.connects,
        .disconnects = link_info.disconnects,
        .beacon_timeouts = link_info.beacon_timeouts,
        .last_disconnect_reason = link_info.last_disconnect_reason,
    };
    char json[2304];
    const bool ok = ykv_provision_diagnostics_full_json(
        json, sizeof(json),
        description != NULL ? description->version : "unknown",
        wifi_mgmt_sta_connected(), wifi_mgmt_ap_active(),
        ip, rssi_valid, rssi,
        wifi_mgmt_join_state(), wifi_mgmt_last_error(),
        generation,
        (uint32_t)memory.total_free,
        (size_t)(portal_html_end - portal_html_start),
        running != NULL ? running->label : "none",
        ykv_ota_state_name((unsigned)ota_state),
        esp_ota_check_rollback_is_possible(),
        &memory_diag,
        &airplay_diag,
        &link_diag);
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

/* Legacy schema-4/NVS compatibility flag, retained only so existing records
 * still parse and serialize. URL validation ignores it and accepts both HTTP
 * and HTTPS unconditionally (operator correction, 2026-12-19). */
static bool current_legacy_insecure_http(void)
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
    if (config == NULL) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    (void)ykv_llm_test_store_load_key(key, config, NULL);
    const size_t json_size = ykv_llm_test_json_size(config, true);
    char *json = json_size != 0U
        ? (char *)memory_plan_alloc(json_size, MEMORY_PLAN_PSRAM_PREFERRED)
        : NULL;
    if (json == NULL) {
        ykv_llm_test_wipe(config);
        free(config);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool ok = ykv_llm_test_public_json(config, json, json_size);
    ykv_llm_test_wipe(config);
    free(config);
    const esp_err_t result = ok
        ? send_json(request, "200 OK", json)
        : send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    free(json);
    return result;
}

static esp_err_t test_config_post_impl(httpd_req_t *request, const char *key,
                                       bool require_voice)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body_max(request, YKV_LLM_TEST_REQUEST_BODY_MAX, &body, &used)) return ESP_OK;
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
    ykv_llm_test_defaults(candidate);
    (void)ykv_llm_test_store_load_key(key, current, NULL);
    const bool allow = current_legacy_insecure_http();
    ykv_config_input_error_t error = {0};
    ykv_config_input_status_t parsed = ykv_llm_test_apply_json(
        current, body, used, allow, candidate, &error);
    memset(body, 0, used);
    free(body);
    /* The previous record is no longer needed once the candidate has been
     * fully parsed/validated; release its prompt before serializing the
     * candidate for NVS so both full-length prompts are not resident during
     * store write. */
    ykv_llm_test_wipe(current);
    free(current);
    if (parsed == YKV_CONFIG_INPUT_OK && require_voice &&
        !ykv_tts_test_config_valid(candidate, allow)) {
        parsed = YKV_CONFIG_INPUT_INCOMPLETE;
        error.field = "voice_id";
    }
    if (parsed != YKV_CONFIG_INPUT_OK) {
        char status_text[40];
        (void)snprintf(status_text, sizeof(status_text), "%d Invalid Configuration",
                       parsed == YKV_CONFIG_INPUT_TOO_LARGE ? 413 : 400);
        ykv_llm_test_wipe(candidate);
        free(candidate);
        return request_error(request, status_text,
                             ykv_config_input_status_name(parsed), error.field);
    }
    const char *store_error = NULL;
    const ykv_llm_test_store_status_t saved =
        ykv_llm_test_store_save_key(key, candidate, &store_error);
    ykv_llm_test_wipe(candidate);
    free(candidate);
    if (saved != YKV_LLM_TEST_STORE_OK) {
        char error_json[96];
        (void)snprintf(error_json, sizeof(error_json), "{\"error\":\"%s\"}",
                       store_error != NULL ? store_error : "store_write");
        return send_json(request, "503 Service Unavailable", error_json);
    }
    if (strcmp(key, YKV_STT_TEST_STORE_KEY) == 0) {
        stt_test_ready_refresh(s_allow_insecure);
    }
    return send_json(request, "200 OK", "{\"saved\":true}");
}

static esp_err_t test_config_delete_impl(httpd_req_t *request,
                                          const char *key)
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
    if (strcmp(key, YKV_STT_TEST_STORE_KEY) == 0) {
        stt_test_ready_refresh(s_allow_insecure);
    }
    return send_json(request, "200 OK", "{\"cleared\":true}");
}

static esp_err_t test_config_post(httpd_req_t *request, const char *key,
                                  bool require_voice)
{
    /* Saving or clearing a stored service record owns the NVS write and its
     * transient JSON/config allocations, so wake must not hold the model in
     * parallel. This also prevents concurrent panel/backup writers. */
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = test_config_post_impl(request, key, require_voice);
    portal_exclusive_release();
    return result;
}

static esp_err_t test_config_delete(httpd_req_t *request, const char *key)
{
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = test_config_delete_impl(request, key);
    portal_exclusive_release();
    return result;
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

static esp_err_t llm_test_request_post_impl(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body_max(request, YKV_LLM_TEST_REQUEST_BODY_MAX, &body, &used)) return ESP_OK;
    const size_t prompt_size = used + 1U;
    char *prompt = (char *)memory_plan_alloc(prompt_size,
                                               MEMORY_PLAN_PSRAM_PREFERRED);
    if (prompt == NULL) {
        memset(body, 0, used);
        free(body);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool parsed_prompt = ykv_llm_test_parse_prompt(body, used, prompt,
                                                         prompt_size);
    memset(body, 0, used);
    free(body);
    if (!parsed_prompt) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return request_error(request, "400 Bad Request", "invalid_input", "input");
    }
    if (!wifi_mgmt_sta_connected()) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    const size_t answer_size = YKV_HTTP_RESPONSE_MAX + 1U;
    char *answer = (char *)memory_plan_alloc(answer_size,
                                               MEMORY_PLAN_PSRAM_PREFERRED);
    if (config == NULL || answer == NULL) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt); free(config); heap_caps_free(answer);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load(config, NULL);
    const bool allow = current_legacy_insecure_http();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_llm_test_config_valid(config, allow)) {
        memset(prompt, 0, prompt_size);
        ykv_llm_test_wipe(config);
        memset(answer, 0, answer_size);
        heap_caps_free(prompt); free(config); heap_caps_free(answer);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    int upstream_status = 0;
    const esp_err_t result = ykv_llm_test_chat(config, allow, prompt, answer,
                                               answer_size, &upstream_status);
    memset(prompt, 0, prompt_size);
    ykv_llm_test_wipe(config);
    heap_caps_free(prompt);
    free(config);
    if (result != ESP_OK) {
        memset(answer, 0, answer_size);
        heap_caps_free(answer);
        return send_upstream_error(request, upstream_status);
    }
    const size_t answer_length = strlen(answer);
    const size_t escaped_size = answer_length * 6U + 1U;
    char *escaped = (char *)memory_plan_alloc(escaped_size,
                                                MEMORY_PLAN_PSRAM_PREFERRED);
    char *response = (char *)memory_plan_alloc(escaped_size + 96U,
                                                 MEMORY_PLAN_PSRAM_PREFERRED);
    if (escaped == NULL || response == NULL) {
        heap_caps_free(escaped); heap_caps_free(response);
        memset(answer, 0, answer_size);
        heap_caps_free(answer);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool escaped_ok = ykv_json_escape(answer, escaped, escaped_size);
    memset(answer, 0, answer_size);
    heap_caps_free(answer);
    if (!escaped_ok) {
        heap_caps_free(escaped); heap_caps_free(response);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    }
    (void)snprintf(response, escaped_size + 96U,
                   "{\"ok\":true,\"status\":%d,\"response\":\"%s\"}",
                   upstream_status, escaped);
    const esp_err_t sent = send_json(request, "200 OK", response);
    memset(escaped, 0, escaped_size);
    memset(response, 0, escaped_size + 96U);
    heap_caps_free(escaped);
    heap_caps_free(response);
    return sent;
}

typedef struct {
    httpd_req_t *request;
    bool started;
} tts_stream_context_t;

/* esp_http_server treats a transient EAGAIN from send() as a fatal response
 * error. With LWIP_SO_SNDTIMEO enabled, lwIP returns EAGAIN when the 15 s send
 * timeout expires without the browser draining any bytes (weak Wi-Fi stall or
 * a slow reader), which cut the chunked WAV without its final chunk and made
 * browsers report "Failed to fetch". The TTS session uses this send override,
 * which backlogs the remaining bytes and retries within a bounded deadline. */
static int tts_send_retry(httpd_handle_t hd, int sockfd, const char *buf,
                          size_t buf_len, int flags)
{
    if (buf == NULL) return HTTPD_SOCK_ERR_INVALID;
    const int64_t start = esp_timer_get_time();
    const int64_t deadline = start + 90000000LL;
    unsigned stalls = 0U;
    for (;;) {
        /* The handler blocks the single httpd task while streaming, so the
         * usual LRU refresh at the end of httpd_sess_process cannot run; keep
         * this session newest so LRU purge cannot close the active response. */
        if (hd != NULL) {
            (void)httpd_sess_update_lru_counter(hd, sockfd);
        }
        const int sent = send(sockfd, buf, buf_len, flags);
        if (sent >= 0) {
            const unsigned waited =
                (unsigned)((esp_timer_get_time() - start) / 1000);
            if (waited >= 1000U) {
                uart_bridge_logf("TTS-SEND: waited %u ms (%u stalls) len=%u sent=%d",
                                 waited, stalls, (unsigned)buf_len, sent);
            }
            return sent;
        }
        if (stalls == 0U) {
            uart_bridge_logf("TTS-SEND: send err no=%d after %u ms len=%u",
                             errno, (unsigned)((esp_timer_get_time() - start) / 1000),
                             (unsigned)buf_len);
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return (errno == EINVAL || errno == EBADF || errno == EFAULT ||
                    errno == ENOTSOCK)
                       ? HTTPD_SOCK_ERR_INVALID : HTTPD_SOCK_ERR_FAIL;
        }
        /* A browser that navigated away leaves the socket readable with EOF;
         * without this check the single httpd task would keep retrying until
         * the deadline and no other request could be served meanwhile. */
        char peek;
        const int peer = recv(sockfd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
        if (peer == 0) {
            uart_bridge_logf("TTS-SEND: peer closed after %u ms",
                             (unsigned)((esp_timer_get_time() - start) / 1000));
            return HTTPD_SOCK_ERR_FAIL;
        }
        /* lwIP's SO_SNDTIMEO makes writes non-blocking, so send() returns
         * EAGAIN as soon as the TCP send buffer is momentarily full; retry
         * with a short delay until the browser drains or the deadline
         * expires. */
        ++stalls;
        vTaskDelay(pdMS_TO_TICKS(20));
        if (esp_timer_get_time() >= deadline) {
            uart_bridge_logf("TTS-SEND: gave up after %u ms (%u stalls)",
                             (unsigned)((esp_timer_get_time() - start) / 1000),
                             stalls);
            return HTTPD_SOCK_ERR_TIMEOUT;
        }
    }
}

static int portal_send_default(httpd_handle_t hd, int sockfd, const char *buf,
                               size_t buf_len, int flags)
{
    (void)hd;
    if (buf == NULL) return HTTPD_SOCK_ERR_INVALID;
    const int sent = send(sockfd, buf, buf_len, flags);
    if (sent >= 0) return sent;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        return HTTPD_SOCK_ERR_TIMEOUT;
    }
    return (errno == EINVAL || errno == EBADF || errno == EFAULT ||
            errno == ENOTSOCK)
               ? HTTPD_SOCK_ERR_INVALID : HTTPD_SOCK_ERR_FAIL;
}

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

static esp_err_t tts_test_request_post_impl(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body_max(request, YKV_LLM_TEST_REQUEST_BODY_MAX, &body, &used)) return ESP_OK;
    const size_t prompt_size = used + 1U;
    char *prompt = (char *)memory_plan_alloc(prompt_size,
                                               MEMORY_PLAN_PSRAM_PREFERRED);
    if (prompt == NULL) {
        memset(body, 0, used);
        free(body);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool parsed_prompt = ykv_tts_test_parse_prompt(body, used, prompt,
                                                         prompt_size);
    memset(body, 0, used);
    free(body);
    if (!parsed_prompt) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return request_error(request, "400 Bad Request", "invalid_input", "input");
    }
    if (!wifi_mgmt_sta_connected()) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, config, NULL);
    const bool allow = current_legacy_insecure_http();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_tts_test_config_valid(config, allow)) {
        memset(prompt, 0, prompt_size);
        ykv_llm_test_wipe(config);
        heap_caps_free(prompt); free(config);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    const int tts_fd = httpd_req_to_sockfd(request);
    if (tts_fd >= 0) {
        const int one = 1;
        (void)setsockopt(tts_fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        (void)httpd_sess_set_send_override(request->handle, tts_fd,
                                           tts_send_retry);
    }
    tts_stream_context_t context = {.request = request, .started = false};
    int upstream_status = 0;
    const esp_err_t result = ykv_tts_test_stream(
        config, allow, prompt, &upstream_status,
        tts_stream_start, tts_stream_write, &context);
    memset(prompt, 0, prompt_size);
    ykv_llm_test_wipe(config);
    heap_caps_free(prompt);
    free(config);
    if (result != ESP_OK && !context.started) {
        if (tts_fd >= 0) {
            (void)httpd_sess_set_send_override(request->handle, tts_fd,
                                               portal_send_default);
        }
        return send_upstream_error(request, upstream_status);
    }
    /* Once the streaming WAV has started the browser cannot be given a JSON
     * error any more. A missing final chunk is reported by browsers as
     * "Failed to fetch"; ending the chunked body cleanly instead delivers the
     * audio that arrived, which the panel patches into a playable WAV. */
    if (!context.started) {
        if (tts_fd >= 0) {
            (void)httpd_sess_set_send_override(request->handle, tts_fd,
                                               portal_send_default);
        }
        return ESP_FAIL;
    }
    const esp_err_t finished = httpd_resp_send_chunk(request, NULL, 0);
    if (tts_fd >= 0) {
        (void)httpd_sess_set_send_override(request->handle, tts_fd,
                                           portal_send_default);
    }
    return finished;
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

static esp_err_t stt_test_request_post_impl(httpd_req_t *request)
{
    if (request->content_len <= 0) {
        return request_error(request, "411 Length Required", "body_required", "body");
    }
    if ((uint64_t)request->content_len < 44U) {
        return request_error(request, "400 Bad Request", "invalid_wav", "body");
    }
    const size_t upload_budget = ykv_stt_budget_wav_bytes(
        heap_caps_get_free_size(MALLOC_CAP_8BIT));
    uart_bridge_logf("STT-REQ: upload budget=%u bytes content=%ld",
                     (unsigned)upload_budget, (long)request->content_len);
    if ((uint64_t)request->content_len > (uint64_t)upload_budget) {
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
    const size_t text_size = YKV_HTTP_RESPONSE_MAX + 1U;
    char *text = (char *)memory_plan_alloc(text_size,
                                             MEMORY_PLAN_PSRAM_PREFERRED);
    if (config == NULL || text == NULL) {
        free(config);
        heap_caps_free(text);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, config, NULL);
    const bool allow = current_legacy_insecure_http();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_stt_test_config_valid(config, allow)) {
        ykv_llm_test_wipe(config);
        free(config);
        heap_caps_free(text);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    stt_request_read_t ctx = {.request = request};
    int upstream_status = 0;
    const esp_err_t result = ykv_stt_test_transcribe(
        config, allow, upload_budget, (size_t)request->content_len,
        stt_request_read, &ctx, text, text_size, &upstream_status);
    ykv_llm_test_wipe(config);
    free(config);
    if (result != ESP_OK) {
        memset(text, 0, text_size);
        heap_caps_free(text);
        if (ctx.invalid_wav) {
            return request_error(request, "400 Bad Request", "invalid_wav", "body");
        }
        return send_upstream_error(request, upstream_status);
    }
    const size_t text_length = strlen(text);
    const size_t escaped_size = text_length * 6U + 1U;
    char *escaped = (char *)memory_plan_alloc(escaped_size,
                                                MEMORY_PLAN_PSRAM_PREFERRED);
    char *response = (char *)memory_plan_alloc(escaped_size + 96U,
                                                 MEMORY_PLAN_PSRAM_PREFERRED);
    if (escaped == NULL || response == NULL) {
        heap_caps_free(escaped);
        heap_caps_free(response);
        memset(text, 0, text_size);
        heap_caps_free(text);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool escaped_ok = ykv_json_escape(text, escaped, escaped_size);
    memset(text, 0, text_size);
    heap_caps_free(text);
    if (!escaped_ok) {
        heap_caps_free(escaped);
        heap_caps_free(response);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"serialization\"}");
    }
    (void)snprintf(response, escaped_size + 96U,
                   "{\"ok\":true,\"status\":%d,\"text\":\"%s\"}",
                   upstream_status, escaped);
    const esp_err_t sent = send_json(request, "200 OK", response);
    memset(escaped, 0, escaped_size);
    memset(response, 0, escaped_size + 96U);
    heap_caps_free(escaped);
    heap_caps_free(response);
    return sent;
}

/* Panel upstream test requests and browser WAV uploads allocate large JSON/TLS
 * buffers and can stay active for many seconds. Keep WakeNet off for the full
 * request and serialize them with recording, turns, backup/restore and manual
 * playback, exactly like the device pipeline. */
static esp_err_t llm_test_request_post(httpd_req_t *request)
{
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = llm_test_request_post_impl(request);
    portal_exclusive_release();
    return result;
}

static esp_err_t tts_test_request_post(httpd_req_t *request)
{
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = tts_test_request_post_impl(request);
    portal_exclusive_release();
    return result;
}

static esp_err_t stt_test_request_post(httpd_req_t *request)
{
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = stt_test_request_post_impl(request);
    portal_exclusive_release();
    return result;
}

/* Voice HAT STT capture: slot 0 only, 16 kHz PCM16 mono. The capture writes
 * 10 ms blocks into a PSRAM ring while a second worker task uploads them with
 * chunked multipart, so the recording length is bounded by the live upload
 * budget (25% of the free heap sampled when the session starts, capped at
 * 30 seconds in stt_budget.h), not by a fixed time limit or a contiguous RAM
 * arena. A short silence after speech ends the capture; the user can also
 * end it early. */
#define STT_RECORD_BYTES_PER_MS 32U
#define STT_RECORD_MIN_SEND_BYTES 3200U
#define STT_RECORD_RING_BYTES 40960U
/* Preferred PSRAM ring (memory_plan.h): the 128 KiB ring is a CPU-only bulk
 * buffer that tolerates provider/TCP read stalls instead of dropping PCM, so
 * it no longer competes with internal SRAM for the 12 KiB upload task stack,
 * the HTTP client buffers or the AFE/wake models. 40 KiB is the minimum
 * fallback that still holds the bounded follow-up pre-roll. */
#define STT_RECORD_RING_PREFERRED_BYTES 131072U
#define STT_RECORD_RING_WAIT_MS 20U
/* While a follow-up waits for speech, keep a bounded pre-roll. The ring can
 * hold only 1280 ms, so a 6000 ms silent window must trim older leading
 * silence instead of overflowing (which would count PCM drops). 1152 ms leaves
 * 128 ms headroom for capture while the upload task is being scheduled and
 * still retains the usual one-second human pause plus speech onset. */
#define STT_RECORD_FOLLOWUP_PREROLL_BYTES (STT_RECORD_RING_BYTES - 4096U)
/* Shared talk-start rule for an initial panel/wake capture and every automatic
 * follow-up: speech ends after the configurable silence_ms, but a turn with no
 * speech closes after the same 6 s observation window. It is not a playback
 * request timeout or a delayed start; audio playback teardown gates each
 * follow-up. Once accepted speech starts, this timer no longer bounds speech. */
#define STT_RECORD_LEVEL_FLOOR 130
#define STT_RECORD_PEAK_LEVEL 1500
#define STT_RECORD_END_LEVEL 90
#define STT_RECORD_NOISE_START 60
#define STT_RECORD_SPEECH_BLOCKS 5U
#define STT_RECORD_NO_SPEECH_MS 6000U
/* The first blocks after the input is enabled carry a turn-on transient: a
 * 2026-12-17 device run logged level_max=391 and peak=594 in a silent room,
 * which used to pass for speech and ended a 1.03 s clip. Talk detection starts
 * only after this warm-up, and a clip needs at least 200 ms of voiced blocks
 * above the release level to be accepted, so a lone click cannot reach the
 * provider. */
#define STT_RECORD_WARMUP_MS 150U
#define STT_RECORD_VOICED_MS 200U
#define STT_RECORD_SLOT 0U
/* audio_product_capture_pcm() reuses the audio session's RX block instead of
 * reserving a multi-kilobyte raw block on the capture stack; the network
 * worker runs the HTTP client on its own stack. */
#define STT_RECORD_TASK_STACK 12288U
#define STT_RECORD_NET_STACK 12288U
/* Capture now only reads I2S and queues MMNR into the AFE worker ring; it
 * shares core 0 with the STT uploader and must still outrank Wi-Fi/lwIP so a
 * 10 ms RX block is drained before the 40 ms DMA queue fills. */
#define STT_RECORD_TASK_PRIORITY 9
/* Uploader must outrank the AFE worker (4, core 1) and the AFE internal task
 * (5, core 1) so it drains the STT ring; at priority 4 it was starved and the
 * 40 KiB ring dropped ~390 of 600 blocks. It blocks on socket I/O anyway. */
#define STT_RECORD_NET_PRIORITY 7
#define STT_RECORD_TASK_CORE 0

typedef enum {
    STT_START_INITIAL = 0,
    STT_START_WAKE,
    STT_START_FOLLOWUP,
} stt_start_mode_t;

typedef enum {
    STT_START_OK = 0,
    STT_START_STA_DOWN,
    STT_START_BUSY,
    STT_START_NOT_CONFIGURED,
    STT_START_MEMORY,
} stt_start_result_t;

typedef enum {
    STT_RECORD_IDLE = 0,
    STT_RECORD_CAPTURING,
    STT_RECORD_TRANSCRIBING,
    STT_RECORD_DONE,
    STT_RECORD_CLOSING,
    STT_RECORD_FAILED,
} stt_record_state_t;

typedef enum {
    STT_RECORD_END_NONE = 0,
    STT_RECORD_END_SILENCE,
    STT_RECORD_END_NO_SPEECH,
} stt_record_end_t;

/* Dynamic text ownership for the STT transcript and pipeline answer. Every
 * read/write happens under s_record_lock; replacing a value allocates the new
 * copy first and wipes/frees the old one only after the swap. */
static void text_release(char **slot)
{
    if (slot == NULL || *slot == NULL) return;
    memset(*slot, 0, strlen(*slot));
    heap_caps_free(*slot);
    *slot = NULL;
}

/* Publish an already heap-owned NUL-terminated string without making another
 * full-length copy. Ownership of `owned` moves to *slot. */
static void text_attach(char **slot, char *owned)
{
    text_release(slot);
    *slot = owned;
}

/* Shrink a heap string to its NUL-terminated length when the allocator can.
 * On failure the original buffer stays valid and is returned unchanged. */
static char *text_shrink(char *value)
{
    if (value == NULL) return NULL;
    const size_t length = strlen(value);
    char *shrunk = (char *)memory_plan_realloc(value, length + 1U,
                                               MEMORY_PLAN_PSRAM_PREFERRED);
    return shrunk != NULL ? shrunk : value;
}

typedef struct {
    stt_record_state_t state;
    volatile unsigned captured;
    volatile unsigned elapsed_ms;
    volatile unsigned dropped;
    volatile bool speech;
    bool followup;
    unsigned max_ms;
    unsigned budget_wav_bytes;
    bool no_speech;
    int upstream_status;
    const char *error;
    char *text;
} stt_record_status_t;

/* Single-producer/single-consumer byte ring. The capture callback is the only
 * writer and the upload worker the only reader; a short mutex protects both
 * indices while the upload worker copies out at most 2 KiB at a time. */
typedef struct {
    uint8_t *data;
    size_t capacity;
    size_t head;
    size_t tail;
    size_t used;
    SemaphoreHandle_t lock;
} stt_ring_t;

#define STT_RING_SIZE_COUNT 6U
static const size_t s_stt_ring_sizes[STT_RING_SIZE_COUNT] = {
    STT_RECORD_RING_PREFERRED_BYTES, 98304U, 81920U, 65536U, 49152U, 40960U
};
/* PSRAM kept free after the ring for the other bulk PSRAM owners (TTS ring
 * cushion, LLM/TTS stream buffers, AirPlay park ring). */
#define STT_RECORD_RING_PSRAM_RESERVE_BYTES (256U * 1024U)

/* Memory-plan ring size: the capture ring is a CPU-only bulk buffer (captured
 * PCM written by the capture callback, copied 2 KiB at a time into the
 * uploader's socket), so it lives in PSRAM first and never competes with the
 * internal SRAM needed for task stacks and DMA blocks. Prefer 128 KiB and
 * fall back through smaller steps only when PSRAM is tight; the allocation
 * itself still falls back to internal RAM inside memory_plan_alloc(). */
static size_t stt_ring_capacity_target(void)
{
    const size_t psram_free = heap_caps_get_free_size(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const size_t by_psram = psram_free > STT_RECORD_RING_PSRAM_RESERVE_BYTES
        ? psram_free - STT_RECORD_RING_PSRAM_RESERVE_BYTES : 0U;
    for (size_t i = 0U; i < STT_RING_SIZE_COUNT; ++i) {
        if (s_stt_ring_sizes[i] <= by_psram) return s_stt_ring_sizes[i];
    }
    return STT_RECORD_RING_BYTES;
}

/* Next smaller candidate for the fallback retry in stt_record_worker(). */
static size_t stt_ring_next_smaller(size_t capacity)
{
    for (size_t i = 0U; i < STT_RING_SIZE_COUNT; ++i) {
        if (s_stt_ring_sizes[i] < capacity) return s_stt_ring_sizes[i];
    }
    return 0U;
}

static bool stt_ring_init(stt_ring_t *ring, size_t capacity)
{
    memset(ring, 0, sizeof(*ring));
    ring->data = (uint8_t *)memory_plan_alloc(capacity,
                                              MEMORY_PLAN_PSRAM_PREFERRED);
    ring->lock = xSemaphoreCreateMutex();
    if (ring->data == NULL || ring->lock == NULL) {
        heap_caps_free(ring->data);
        ring->data = NULL;
        if (ring->lock != NULL) vSemaphoreDelete(ring->lock);
        ring->lock = NULL;
        return false;
    }
    ring->capacity = capacity;
    return true;
}

static void stt_ring_free(stt_ring_t *ring)
{
    if (ring->lock != NULL) vSemaphoreDelete(ring->lock);
    heap_caps_free(ring->data);
    memset(ring, 0, sizeof(*ring));
}

static bool stt_ring_push(stt_ring_t *ring, const uint8_t *source, size_t length)
{
    (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
    if (length > ring->capacity - ring->used) {
        (void)xSemaphoreGive(ring->lock);
        return false;
    }
    const size_t first = ring->capacity - ring->head;
    const size_t take = length < first ? length : first;
    memcpy(ring->data + ring->head, source, take);
    if (length > take) memcpy(ring->data, source + take, length - take);
    ring->head = (ring->head + length) % ring->capacity;
    ring->used += length;
    (void)xSemaphoreGive(ring->lock);
    return true;
}

static size_t stt_ring_pop(stt_ring_t *ring, uint8_t *destination,
                           size_t capacity)
{
    (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
    const size_t take = capacity < ring->used ? capacity : ring->used;
    const size_t first = ring->capacity - ring->tail;
    const size_t part = take < first ? take : first;
    if (take != 0U) memcpy(destination, ring->data + ring->tail, part);
    if (take > part) memcpy(destination + part, ring->data, take - part);
    ring->tail = (ring->tail + take) % ring->capacity;
    ring->used -= take;
    (void)xSemaphoreGive(ring->lock);
    return take;
}

/* Discard the oldest bytes above the bounded follow-up pre-roll. Only the
 * upload task (the ring's sole reader) calls this while capture is waiting
 * for accepted speech; the capture callback's producer side is unchanged and
 * never waits. Initial/wake captures and accepted speech are never trimmed. */
static size_t stt_ring_trim(stt_ring_t *ring, size_t keep)
{
    (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
    size_t discard = 0U;
    if (ring->used > keep) {
        discard = ring->used - keep;
        ring->tail = (ring->tail + discard) % ring->capacity;
        ring->used = keep;
    }
    (void)xSemaphoreGive(ring->lock);
    return discard;
}

typedef struct {
    ykv_llm_test_config_t *config;
    bool allow_insecure;
    bool from_wake;
    bool followup;
    stt_ring_t ring;
    SemaphoreHandle_t start_gate;
    SemaphoreHandle_t capture_done;
    volatile bool done;
    volatile bool abort;
    volatile bool capture_failed;
    volatile bool local_close;
    volatile unsigned captured;
    volatile unsigned trimmed;
    volatile unsigned dropped;
    int64_t capture_call_us;
    int64_t first_block_us;
    unsigned active_ms;
    unsigned silence_ms;
    unsigned silence_limit_ms;
    unsigned no_speech_limit_ms;
    volatile unsigned active_blocks;
    int noise;
    int max_level;
    int peak;
    bool speech;
    stt_record_end_t ended;
    /* Live upload budget for this session: max WAV bytes and max PCM bytes. */
    size_t budget_wav_bytes;
    size_t budget_pcm_bytes;
    volatile bool budget_exhausted;
} stt_capture_t;

static stt_record_status_t s_record;
static SemaphoreHandle_t s_record_lock;
static volatile bool s_record_stop;
static volatile bool s_record_stop_requested;
static volatile bool s_handoff_cancel;
static int64_t s_successful_playback_us;
static int64_t s_followup_requested_us;

/* Temporary device-side timing evidence: completed playback to the first
 * captured PCM. This does not gate or extend the configured no-speech window. */
void portal_note_successful_playback(void)
{
    s_successful_playback_us = esp_timer_get_time();
}
/* A follow-up reservation is owned by the completed pipeline task until its
 * successor accepts the worker-busy ownership, or the reservation is ended. */
static bool s_followup_reserved;
/* True from accepted record start until the capture worker AND its upload/
 * pipeline worker have fully released their buffers. A capture error such as
 * no_speech is published from the capture task while the upload worker is
 * still alive, so state alone must not allow a second overlapping start. */
static bool s_record_worker_busy;
/* Number of status streams currently holding transcript/answer pointers that
 * were resolved under s_record_lock. Start refuses a new record while any is
 * in flight so those heap buffers cannot be released mid-response. */
static unsigned s_status_readers;
/* Portal-owned exclusive operation (backup/restore, manual playback, config
 * write) that must block wake-triggered and HTTP recording even when the
 * product turn state is absent (complete=false). */
static bool s_portal_exclusive;
/* Cached validity of the stttest record, refreshed after every store/config
 * change so WakeNet only listens while a recording can actually start. */
static bool s_stt_ready;
static bool s_stt_ready_known;

/* Device-side chain that runs right after a device STT transcript: the
 * unchanged transcript goes to the saved LLM test settings, the answer to the
 * saved TTS test settings, and the streamed WAV is decoded into the Voice HAT.
 * s_record_lock protects the published pipeline state, error and answer. */
typedef enum {
    PIPELINE_IDLE = 0,
    PIPELINE_LLM,
    PIPELINE_TTS,
    PIPELINE_DONE,
    PIPELINE_FAILED,
} pipeline_state_t;

typedef struct {
    pipeline_state_t state;
    pipeline_state_t failed_at;
    const char *error;
    int error_status;
    int llm_status;
    int tts_status;
    unsigned bytes;
    unsigned samples;
    char *answer;
} pipeline_status_t;

static pipeline_status_t s_pipeline;
/* Early pipeline streams: opened by the first STT delta (LLM body) and the
 * first LLM content delta (TTS body) on the upload task. s_record_worker_busy
 * serializes them; pipeline_run() adopts and clears both. */
static ykv_llm_stream_request_t *s_early_llm;
static ykv_llm_test_config_t *s_early_llm_config;
static int s_early_llm_status;
static bool s_early_llm_write_failed;
static bool s_early_llm_logged;
static bool s_early_llm_attempted;
static char *s_early_llm_raw;
static size_t s_early_llm_raw_length;

/* Claims both the portal exclusive guard and, when a product turn exists, the
 * turn exclusion state. s_portal_exclusive is serialized by s_record_lock;
 * config/wifi/backup paths also hold s_lock, while manual playback calls this
 * without s_lock. It stops wake-triggered and HTTP recording during those
 * operations even when complete=false has no turn state. */
static bool portal_exclusive_begin(void)
{
    if (s_record_lock == NULL) return false;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const bool busy = s_portal_exclusive || s_record_worker_busy ||
                      s_status_readers != 0U ||
                      s_record.state == STT_RECORD_CAPTURING ||
                      s_record.state == STT_RECORD_TRANSCRIBING ||
                      s_pipeline.state == PIPELINE_LLM ||
                      s_pipeline.state == PIPELINE_TTS ||
                      airplay_media_is_active() ||
                      airplay_media_is_parked();
    if (!busy) s_portal_exclusive = true;
    (void)xSemaphoreGive(s_record_lock);
    if (busy) return false;
    if (!turn_exclusive_acquire()) {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        s_portal_exclusive = false;
        (void)xSemaphoreGive(s_record_lock);
        return false;
    }
    s_turn_abort = false;
    wake_set_enabled(false);
    return true;
}

static void portal_exclusive_release(void)
{
    turn_exclusive_release();
    if (s_record_lock != NULL) {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        /* A successful publish/restore/OTA arms the deferred restart; keep wake
         * and new recordings blocked until main resets the device. */
        if (!s_restart_pending_published && !portal_ota_restart_requested()) {
            s_portal_exclusive = false;
        }
        (void)xSemaphoreGive(s_record_lock);
    }
}

static const char *pipeline_state_name(pipeline_state_t state)
{
    switch (state) {
    case PIPELINE_LLM: return "llm";
    case PIPELINE_TTS: return "tts";
    case PIPELINE_DONE: return "done";
    case PIPELINE_FAILED: return "error";
    default: return "idle";
    }
}

static void pipeline_run(char *transcript);
static stt_start_result_t stt_record_start_common(stt_start_mode_t mode);
static bool stt_record_try_followup_locked(void);

static void stt_record_end_locked(bool idle)
{
    s_followup_reserved = false;
    s_record_worker_busy = false;
    if (!idle) return;
    /* A silent follow-up has no result to display. All status readers have
     * left before their transcript/answer pointers are released. */
    s_record.state = STT_RECORD_IDLE;
    s_record.captured = 0U;
    s_record.elapsed_ms = 0U;
    s_record.dropped = 0U;
    s_record.speech = false;
    s_record.followup = false;
    s_record.max_ms = 0U;
    s_record.budget_wav_bytes = 0U;
    s_record.no_speech = false;
    s_record.upstream_status = 0;
    s_record.error = NULL;
    text_release(&s_record.text);
    s_pipeline.state = PIPELINE_IDLE;
    s_pipeline.failed_at = PIPELINE_IDLE;
    s_pipeline.error = NULL;
    s_pipeline.error_status = 0;
    s_pipeline.llm_status = 0;
    s_pipeline.tts_status = 0;
    s_pipeline.bytes = 0U;
    s_pipeline.samples = 0U;
    text_release(&s_pipeline.answer);
}

/* ---- AirPlay preemption and AirPlay-time wake coordination -------------- */
static bool portal_audio_abort_check(void)
{
    return s_turn_abort;
}

static void portal_airplay_abort_turn(void)
{
    s_turn_abort = true;
    turn_cancel_active();
    /* Stop the thinking prompt (releases the audio session after its short
     * fade-out) and end any active STT capture locally so the AirPlay player
     * task can acquire the audio lock. No provider request or red LED follows:
     * the capture closes as a normal no-speech/user stop. */
    if (ykv_thinking_active()) ykv_thinking_stop();
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    if (s_record.state == STT_RECORD_CAPTURING) {
        s_record_stop = true;
        s_record_stop_requested = true;
    }
    if (s_followup_reserved) {
        if (s_status_readers == 0U) {
            s_handoff_cancel = false;
            stt_record_end_locked(false);
        } else {
            s_handoff_cancel = true;
        }
    }
    status_led_set_listening(false);
    status_led_set_processing(false);
    (void)xSemaphoreGive(s_record_lock);
}

static void portal_airplay_prepare(void *ctx)
{
    (void)ctx;
    s_airplay_pause_next = false;
    if (turn_is_busy() || portal_pipeline_busy()) {
        uart_bridge_logf("AIRPLAY: preempting active voice turn");
        portal_airplay_abort_turn();
    }
    /* Release the normal two-mic wake listener so the AirPlay player can take
     * the shared audio session; AirPlay-time wake uses its own AFE task. */
    wake_set_enabled(false);
}

static const airplay_callbacks_t kAirplayCallbacks = {
    .prepare = portal_airplay_prepare,
};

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

/* Capture callback: runs once per 10 ms block inside audio_product_capture_pcm.
 * The I2S RX DMA holds roughly 40 ms, so this must not wait: the block is
 * copied into the ring without blocking and the network worker drains it. */
static bool stt_record_block(const int16_t *samples, size_t count,
                             const ykv_afe_frame_info_t *info, void *opaque)
{
    stt_capture_t *ctx = (stt_capture_t *)opaque;
    if (count == 0U || count > AUDIO_PRODUCT_BLOCK_SAMPLES) {
        return false;
    }
    const bool afe_vad_speech = info != NULL && info->speech;
    unsigned sum = 0U;
    int block_peak = 0;
    for (unsigned i = 0U; i < (unsigned)count; ++i) {
        const int value = samples[i];
        const int absolute = value < 0 ? -value : value;
        sum += (unsigned)absolute;
        if (absolute > block_peak) block_peak = absolute;
    }
    const int level = (int)(sum / (unsigned)count);
    if (ctx->followup && ctx->first_block_us == 0) {
        ctx->first_block_us = esp_timer_get_time();
        uart_bridge_logf("FOLLOWUP: audio first-block handoff_ms=%u capture_call_ms=%u "
                         "level=%d peak=%d",
                         (unsigned)((ctx->first_block_us - s_successful_playback_us) / 1000),
                         (unsigned)((ctx->capture_call_us - s_successful_playback_us) / 1000),
                         level, block_peak);
    }
    if (!stt_ring_push(&ctx->ring, (const uint8_t *)samples,
                       count * sizeof(int16_t))) {
        ++ctx->dropped;
    }
    ctx->captured += (unsigned)(count * sizeof(int16_t));
    const unsigned elapsed_ms = ctx->captured / STT_RECORD_BYTES_PER_MS;
    s_record.captured = ctx->captured - ctx->trimmed;
    s_record.elapsed_ms = elapsed_ms;
    s_record.dropped = ctx->dropped;
    s_record.speech = ctx->speech;
    /* The live budget is a byte allowance, not a RAM reservation. Reaching it
     * ends the capture cleanly and uploads everything captured so far. */
    if (ctx->budget_pcm_bytes != 0U &&
        (size_t)ctx->captured >= ctx->budget_pcm_bytes) {
        ctx->budget_exhausted = true;
        return false;
    }
    /* Follow-up uses exactly the same capture/VAD/warmup as a panel or wake
     * start. Only the no-speech window changes; the early PCM is still kept. */
    if (elapsed_ms < STT_RECORD_WARMUP_MS) {
        if (level > 0 && level < ctx->noise * 2) {
            ctx->noise = (ctx->noise * 7 + level) / 8;
        }
        return true;
    }
    if (level > ctx->max_level) ctx->max_level = level;
    if (block_peak > ctx->peak) ctx->peak = block_peak;

    const int start_threshold = ctx->noise * 2 > STT_RECORD_LEVEL_FLOOR
        ? ctx->noise * 2 : STT_RECORD_LEVEL_FLOOR;
    const int end_threshold = ctx->noise * 3 / 2 > STT_RECORD_END_LEVEL
        ? ctx->noise * 3 / 2 : STT_RECORD_END_LEVEL;
    const bool active = afe_vad_speech || level > start_threshold ||
                        block_peak > STT_RECORD_PEAK_LEVEL;
    if (!ctx->speech) {
        if (level < ctx->noise * 2 && level > 0) {
            ctx->noise = (ctx->noise * 31 + level) / 32;
        }
        if (active) {
            ++ctx->active_blocks;
            ctx->active_ms += 10U;
            if (ctx->active_blocks >= STT_RECORD_SPEECH_BLOCKS) {
                ctx->speech = true;
                ctx->silence_ms = 0U;
                s_record.speech = true;
            }
        } else {
            ctx->active_blocks = 0U;
        }
        if (!ctx->speech && elapsed_ms >= ctx->no_speech_limit_ms) {
            /* Both capture modes use STT_RECORD_NO_SPEECH_MS. In a follow-up
             * this window starts only at actual successful playback teardown;
             * it is not measured from the TTS request or final HTTP packet. */
            ctx->ended = STT_RECORD_END_NO_SPEECH;
            return false;
        }
        return true;
    }
    if (afe_vad_speech || level > end_threshold ||
        block_peak > STT_RECORD_PEAK_LEVEL) {
        ctx->silence_ms = 0U;
        ctx->active_ms += 10U;
    } else {
        ctx->silence_ms += 10U;
    }
    if (ctx->silence_ms >= ctx->silence_limit_ms) {
        /* Speech was announced on a burst that never became a voiced span
         * (a click or a door slam); report it as no speech instead of sending
         * it upstream to be hallucinated into text. */
        ctx->ended = ctx->active_ms >= STT_RECORD_VOICED_MS
            ? STT_RECORD_END_SILENCE : STT_RECORD_END_NO_SPEECH;
        return false;
    }
    return true;
}

/* Pull callback for the chunked upload: blocks until a captured block is
 * available and returns false once the capture is complete and drained. */
static bool stt_record_read(void *opaque, uint8_t *buffer, size_t capacity,
                            size_t *received)
{
    stt_capture_t *ctx = (stt_capture_t *)opaque;
    for (;;) {
        if (ctx->abort) return false;
        const size_t taken = stt_ring_pop(&ctx->ring, buffer, capacity);
        if (taken != 0U) {
            *received = taken;
            return true;
        }
        if (ctx->done) return false;
        vTaskDelay(pdMS_TO_TICKS(STT_RECORD_RING_WAIT_MS));
    }
}

/* Free the raw early-transcript copy (wiped before release). */
static void stt_early_raw_release(void)
{
    if (s_early_llm_raw != NULL) {
        memset(s_early_llm_raw, 0, s_early_llm_raw_length + 1U);
        heap_caps_free(s_early_llm_raw);
        s_early_llm_raw = NULL;
    }
    s_early_llm_raw_length = 0U;
}

/* Append one raw STT delta for the final transcript comparison. Failure keeps
 * the early stream unusable and causes the normal LLM request fallback. */
static bool stt_early_raw_append(const char *text, size_t length)
{
    if (text == NULL || length == 0U) return true;
    if (length > YKV_STT_RESPONSE_MAX - s_early_llm_raw_length) return false;
    char *grown = (char *)memory_plan_realloc(
        s_early_llm_raw, s_early_llm_raw_length + length + 1U,
        MEMORY_PLAN_PSRAM_PREFERRED);
    if (grown == NULL) return false;
    s_early_llm_raw = grown;
    memcpy(s_early_llm_raw + s_early_llm_raw_length, text, length);
    s_early_llm_raw_length += length;
    s_early_llm_raw[s_early_llm_raw_length] = '\0';
    return true;
}

/* STT SSE delta callback: the first delta opens the LLM stream:true request
 * body (chunked) and each delta appends its escaped transcript bytes. A write
 * failure does not abort STT; pipeline_run falls back to the normal request. */
static bool stt_early_delta(const char *text, size_t length, void *ctx)
{
    (void)ctx;
    if (length == 0U) return true;
    if (!stt_early_raw_append(text, length)) s_early_llm_write_failed = true;
    if (!s_early_llm_attempted) {
        s_early_llm_attempted = true;
        ykv_llm_test_config_t *early_cfg =
            (ykv_llm_test_config_t *)malloc(sizeof(*early_cfg));
        if (early_cfg != NULL) {
            ykv_llm_test_defaults(early_cfg);
            if (ykv_llm_test_store_load(early_cfg, NULL) ==
                    YKV_LLM_TEST_STORE_OK &&
                ykv_llm_test_config_valid(early_cfg, true)) {
                s_early_llm = ykv_llm_stream_begin(
                    early_cfg, "", &s_early_llm_status, NULL, NULL);
                if (s_early_llm != NULL) {
                    s_early_llm_config = early_cfg;
                    early_cfg = NULL;
                }
            }
            if (early_cfg != NULL) {
                ykv_llm_test_wipe(early_cfg);
                free(early_cfg);
            }
        }
    }
    if (s_early_llm == NULL || s_early_llm_write_failed) return true;
    if (ykv_llm_stream_text(s_early_llm, text, length) != ESP_OK) {
        s_early_llm_write_failed = true;
        return true;
    }
    if (!s_early_llm_logged) {
        s_early_llm_logged = true;
        uart_bridge_logf("PIPE: early llm first delta");
    }
    return true;
}

/* Upload worker: waits for the first 100 ms (or for an early end), streams the
 * ring to the provider, publishes the transcript and frees the shared state
 * only after the capture task has left the ring. A silent follow-up never
 * reaches the provider merely because its ring contains 100 ms of PCM. */
static void stt_record_net(void *argument)
{
    stt_capture_t *ctx = (stt_capture_t *)argument;
    /* Only the capture worker takes start_gate. The network task is created
     * after that gate is released, so it must not consume a second token.
     * The initial path retains early streaming at 100 ms. A follow-up starts
     * draining as soon as speech is accepted, never merely because PCM exists:
     * a silent 6000 ms observation window makes no provider request. While
     * waiting, trim only older leading silence beyond the bounded pre-roll so
     * the ring cannot overflow before speech arrives. */
    while (!ctx->done &&
           (ctx->followup ? !ctx->speech
                          : ctx->captured < STT_RECORD_MIN_SEND_BYTES)) {
        if (s_record_stop_requested) break;
        if (ctx->followup && !ctx->speech) {
            /* Keep the bounded pre-roll plus every block in the current
             * unconfirmed active run. Thus 5 active blocks can complete the
             * unchanged speech gate without losing their onset to trimming.
             * The pre-roll is capped at the 40 KiB contract (1152 ms) even
             * when the PSRAM ring is larger: uploading seconds of leading
             * silence makes the STT provider drop the first word. The
             * capacity-dependent headroom still applies to small rings. */
            const unsigned pending = ctx->active_blocks;
            const size_t ring_preroll = ctx->ring.capacity >= 4096U
                ? ctx->ring.capacity - 4096U
                : STT_RECORD_FOLLOWUP_PREROLL_BYTES;
            const size_t preroll = ring_preroll < STT_RECORD_FOLLOWUP_PREROLL_BYTES
                ? ring_preroll : STT_RECORD_FOLLOWUP_PREROLL_BYTES;
            const size_t keep = preroll +
                (size_t)(pending > 5U ? 5U : pending) *
                    AUDIO_PRODUCT_BLOCK_SAMPLES * sizeof(int16_t);
            const size_t trimmed = stt_ring_trim(&ctx->ring, keep);
            if (trimmed != 0U) ctx->trimmed += (unsigned)trimmed;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    /* A local no-speech/stop close has no provider result. Otherwise keep
     * draining the PSRAM ring during capture so accepted speech is not
     * truncated after the first buffer full. Capture errors stay visible. */
    /* Take the token once below, even when upload is deliberately skipped.
     * Every buffer/state release is serialized at that common point instead
     * of deleting state on a separate early local-close branch. */
    bool local_close = ctx->local_close ||
                       (ctx->followup && s_record_stop_requested);
    char *text = NULL;
    size_t text_capacity = 0U;
    int upstream_status = 0;
    size_t pcm_bytes = 0U;
    esp_err_t result = ESP_ERR_INVALID_STATE;
    const size_t text_size = YKV_STT_RESPONSE_MAX + 1U;
    if (!local_close &&
        (!ctx->done || ctx->captured >= STT_RECORD_MIN_SEND_BYTES)) {
        text = (char *)memory_plan_alloc(text_size,
                                         MEMORY_PLAN_PSRAM_PREFERRED);
        if (text == NULL) {
            uart_bridge_logf("STT-REC: alloc failed part=text bytes=%u free=%lu largest=%lu",
                             (unsigned)text_size,
                             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            result = ESP_ERR_NO_MEM;
        } else {
            text_capacity = text_size;
            uart_bridge_logf("STT-REC: heap before-upload free=%lu largest=%lu",
                             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            s_early_llm = NULL;
            s_early_llm_config = NULL;
            s_early_llm_status = 0;
            s_early_llm_write_failed = false;
            s_early_llm_logged = false;
            s_early_llm_attempted = false;
            stt_early_raw_release();
            result = ykv_stt_test_transcribe_stream_ex(
                ctx->config, ctx->allow_insecure, ctx->budget_wav_bytes,
                stt_record_read, ctx, text, text_size, &upstream_status,
                &pcm_bytes, stt_early_delta, NULL);
            uart_bridge_logf("STT-REC: heap after-upload result=%d status=%d "
                             "pcm=%u free=%lu largest=%lu stack=%u",
                             (int)result, upstream_status, (unsigned)pcm_bytes,
                             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                             (unsigned)uxTaskGetStackHighWaterMark(NULL));
            /* A short transcript must not keep a full 16 KiB block resident
             * through the LLM and TTS stages. */
            if (result == ESP_OK) {
                const size_t shrunk_size = strlen(text) + 1U;
                char *shrunk = text_shrink(text);
                if (shrunk != NULL) {
                    text = shrunk;
                    text_capacity = shrunk_size;
                }
                uart_bridge_logf("STT-REC: transcript chars=%u free=%lu largest=%lu",
                                 shrunk != NULL ? (unsigned)(shrunk_size - 1U) : 0U,
                                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                                 (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            }
        }
    }
    const bool failed = !local_close && result != ESP_OK;
    bool publish_transcript = !local_close && !failed;
    bool run_pipeline = false;
    const char *transcript = NULL;
    if (failed) {
        /* Serialize stop publication with the capture worker's final state
         * update. Its following done/semaphore signal releases the buffers. */
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        ctx->abort = true;
        s_record_stop = true;
        (void)xSemaphoreGive(s_record_lock);
        if (!s_turn_abort) {
            ykv_thinking_stop();
            status_led_report_error();
        }
        uart_bridge_logf("STT-REC: upstream failed err=%d status=%d pcm=%u",
                         (int)result, upstream_status, (unsigned)pcm_bytes);
    }
    if (local_close || text != NULL || result == ESP_ERR_NO_MEM) {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        /* A Stop can arrive while the socket request is active. Re-evaluate
         * it under the publication lock so a fast late transcript can not
         * overwrite CLOSING or start another LLM/TTS response. */
        local_close = local_close || (ctx->followup && s_record_stop_requested);
        /* Checked under the lock: the capture task sets this flag before it
         * publishes `no_speech`/`too_short`, and that error must win over a
         * transcript the provider produced for a clip we are discarding. */
        if (!local_close && !ctx->capture_failed) {
            if (publish_transcript && (text == NULL || text[0] == '\0')) {
                publish_transcript = false;
                if (ctx->followup) {
                    /* Empty/decode-free follow-up transcript: make no upstream
                     * LLM request and manufacture no additional answer. */
                    local_close = true;
                    ctx->abort = true;
                    ctx->speech = false;
                }
            }
            s_record.captured = (unsigned)pcm_bytes;
            s_record.elapsed_ms = (unsigned)pcm_bytes / STT_RECORD_BYTES_PER_MS;
            s_record.upstream_status = upstream_status;
            if (publish_transcript && text != NULL) {
                /* Move the transcript buffer to the published slot; the
                 * pipeline below receives the same pointer and attaches the
                 * final answer only once the LLM stage succeeds. */
                text_attach(&s_record.text, text);
                text = NULL;
                text_capacity = 0U;
                s_record.error = NULL;
                s_record.state = STT_RECORD_DONE;
                /* Publish the LLM stage together with the transcript so a
                 * new record request cannot slip in before the chain starts. */
                s_pipeline.state = PIPELINE_LLM;
                s_pipeline.failed_at = PIPELINE_IDLE;
                s_pipeline.error = NULL;
                s_pipeline.error_status = 0;
                s_pipeline.llm_status = 0;
                s_pipeline.tts_status = 0;
                s_pipeline.bytes = 0U;
                s_pipeline.samples = 0U;
                text_release(&s_pipeline.answer);
                run_pipeline = true;
                transcript = s_record.text;
            } else {
                text_release(&s_record.text);
                s_record.error = result == ESP_ERR_NO_MEM
                    ? "memory" : stt_upstream_error_name(upstream_status);
                s_record.state = STT_RECORD_FAILED;
                if (!s_turn_abort) status_led_report_error();
            }
        }
        /* A locally closed turn (silence/no-speech, user Stop or a collapsed
         * follow-up) ends the listening/processing LED indication here. */
        if (local_close) {
            status_led_set_listening(false);
            status_led_set_processing(false);
        }
        (void)xSemaphoreGive(s_record_lock);
    }
    /* Initial recording may upload early, but teardown still waits for the
     * capture worker's one and only completion token. */
    (void)xSemaphoreTake(ctx->capture_done, portMAX_DELAY);
    stt_ring_free(&ctx->ring);
    ykv_llm_test_wipe(ctx->config);
    free(ctx->config);
    vSemaphoreDelete(ctx->capture_done);
    free(ctx);
    if (text != NULL) {
        /* Wipe only the live allocation: text_shrink() may have reduced it
         * from text_size to the transcript length. */
        memset(text, 0, text_capacity);
        heap_caps_free(text);
    }
    /* The published transcript is owned by s_record.text; pipeline_run copies
     * nothing and moves ownership of the answer back on success. */
    if (!run_pipeline || transcript == NULL) {
        if (s_early_llm != NULL) ykv_llm_stream_free(s_early_llm);
        if (s_early_llm_config != NULL) {
            ykv_llm_test_wipe(s_early_llm_config);
            free(s_early_llm_config);
        }
        s_early_llm = NULL;
        s_early_llm_config = NULL;
        stt_early_raw_release();
    }
    if (run_pipeline && transcript != NULL) {
        /* An AirPlay ANNOUNCE that preempted this turn during STT/LLM/TTS has
         * already cleared s_airplay_pause_next and owns the speaker; do not
         * play TTS over it or claim a command for the parked AirPlay session. */
        if (s_airplay_pause_next) {
            s_airplay_pause_next = false;
            uart_bridge_logf("AIRPLAY: wake command accepted; stopping session");
            airplay_request_stop();
        }
        pipeline_run((char *)transcript);
    }
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    /* The ring/config/capture semaphore are already gone. PIPELINE_DONE is
     * published only after a playback was started and successfully finished. */
    bool handed_off = false;
    if (run_pipeline && s_pipeline.state == PIPELINE_DONE && !s_handoff_cancel) {
        /* Ownership stays reserved until the only possible handoff: the final
         * in-flight status reader, or this completion path when none exists. */
        s_followup_reserved = true;
        s_followup_requested_us = esp_timer_get_time();
        if (s_status_readers == 0U) handed_off = stt_record_try_followup_locked();
    }
    const bool awaiting_status_handoff = !local_close && s_followup_reserved &&
                                         s_status_readers != 0U;
    uart_bridge_logf("FOLLOWUP: completion run=%u pipeline=%d reserved=%u "
                     "handoff=%u readers=%u cancel=%u",
                     run_pipeline ? 1U : 0U, (int)s_pipeline.state,
                     s_followup_reserved ? 1U : 0U, handed_off ? 1U : 0U,
                     s_status_readers, s_handoff_cancel ? 1U : 0U);
    if (!handed_off && !awaiting_status_handoff) {
        stt_record_end_locked(local_close);
        status_led_set_listening(false);
        status_led_set_processing(false);
        if (local_close) {
            uart_bridge_logf("FOLLOWUP: closed without speech");
        }
    } else if (handed_off) {
        /* A successful playback that hands off to the follow-up window ends
         * the processing pulse and shows solid green while waiting for the
         * user's next speech (or until the silent window closes). */
        status_led_set_listening(true);
    }
    s_handoff_cancel = false;
    (void)xSemaphoreGive(s_record_lock);
    if (s_airplay_pause_next) {
        /* AirPlay was parked by a wake-word: a recognized command ends the
         * session (the answer plays normally), while a silent/aborted turn
         * resumes the paused session from its exact frame/position. */
        s_airplay_pause_next = false;
        uart_bridge_logf("AIRPLAY: wake silent; resuming session");
        airplay_resume();
    }
    vTaskDelete(NULL);
}

static void stt_record_fail(const char *error)
{
    const bool airplay_parked = s_airplay_pause_next;
    s_airplay_pause_next = false;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_record.error = error;
    text_release(&s_record.text);
    s_record.state = STT_RECORD_FAILED;
    s_record_worker_busy = false;
    (void)xSemaphoreGive(s_record_lock);
    if (airplay_parked) {
        /* An AirPlay-paused wake that could not start recording returns to the
         * paused session instead of leaving it parked forever. */
        airplay_resume();
    }
    status_led_report_error();
}

static void stt_record_worker(void *argument)
{
    stt_capture_t *ctx = (stt_capture_t *)argument;
    /* A higher-priority capture worker may run before its creator finishes
     * publishing the new turn, even though both hold/pass s_record_lock. Wait
     * here until that publication is complete so it cannot be reset by an
     * older creator after this worker has already accepted PCM. */
    (void)xSemaphoreTake(ctx->start_gate, portMAX_DELAY);
    /* Answer a wake-word start with a short chime before opening the
     * microphone. The accepted start already owns the portal/audio state, and
     * audio_play_wake_tone() finishes the playback session before capture
     * takes the audio lock, so the chime cannot overlap another playback or be
     * recorded by this turn. Play it before the heap-aware ring sizing: the
     * playback session keeps a persistent 3 KiB RX-drain task, and sizing the
     * ring afterwards accounts for that heap instead of letting the upload
     * starve. The panel record button passes from_wake=false and stays
     * silent. */
    if (ctx->from_wake) {
        const esp_err_t tone = audio_play_wake_tone();
        if (tone != ESP_OK) {
            uart_bridge_logf("WAKE-TONE: answer failed result=%d", (int)tone);
        }
        status_led_set_listening(true);
    }
    /* Start at the heap-aware target and step down if the ring leaves too
     * little contiguous heap for the 12 KiB upload task stack or its sync
     * objects. The capture task itself needs no ring until this succeeds. */
    size_t ring_capacity = stt_ring_capacity_target();
    bool resources_ready = false;
    while (ring_capacity != 0U) {
        if (stt_ring_init(&ctx->ring, ring_capacity)) {
            ctx->capture_done = xSemaphoreCreateBinary();
            if (ctx->capture_done != NULL &&
                /* One step below the capture task so a block is always taken
                 * before the uploader resumes; the uploader blocks on the
                 * socket, not on CPU. */
                xTaskCreatePinnedToCore(stt_record_net, "stt_net",
                                        STT_RECORD_NET_STACK, ctx,
                                        STT_RECORD_NET_PRIORITY, NULL,
                                        1) == pdPASS) {
                resources_ready = true;
                break;
            }
            if (ctx->capture_done != NULL) {
                vSemaphoreDelete(ctx->capture_done);
                ctx->capture_done = NULL;
            }
            stt_ring_free(&ctx->ring);
        }
        ring_capacity = stt_ring_next_smaller(ring_capacity);
    }
    if (!resources_ready) {
        /* stt_record_fail takes the creator's s_record_lock; open this start
         * gate before publishing the failure instead of self-deadlocking. */
        uart_bridge_logf("STT-REC: alloc failed part=ring-task");
        memory_plan_log("stt-alloc-failed");
        xSemaphoreGive(ctx->start_gate);
        stt_record_fail("memory");
        vSemaphoreDelete(ctx->start_gate);
        ykv_llm_test_wipe(ctx->config);
        free(ctx->config);
        free(ctx);
        vTaskDelete(NULL);
        return;
    }
    /* Live budget: 25% of the free heap at this wake/start moment, after the
     * wake tone and before AFE/STT allocations, capped at 30 seconds of
     * 16 kHz mono PCM16 (stt_budget.h); the recording itself streams through
     * the PSRAM ring and never reserves this amount. */
    const size_t free_now = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const size_t budget_wav = ykv_stt_budget_wav_bytes(free_now);
    ctx->budget_wav_bytes = budget_wav;
    ctx->budget_pcm_bytes = budget_wav > YKV_STT_WAV_HEADER_BYTES
        ? budget_wav - YKV_STT_WAV_HEADER_BYTES : 0U;
    const unsigned budget_ms = ykv_stt_budget_ms(budget_wav);
    {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        s_record.max_ms = budget_ms;
        s_record.budget_wav_bytes = (unsigned)budget_wav;
        (void)xSemaphoreGive(s_record_lock);
    }
    uart_bridge_logf("STT-REC: budget free=%lu pct=%u wav=%u ms=%u",
                     (unsigned long)free_now, (unsigned)YKV_STT_BUDGET_PERCENT,
                     (unsigned)budget_wav, budget_ms);
    if (budget_wav == 0U) {
        xSemaphoreGive(ctx->start_gate);
        stt_record_fail("memory");
        vSemaphoreDelete(ctx->start_gate);
        ykv_llm_test_wipe(ctx->config);
        free(ctx->config);
        free(ctx);
        vTaskDelete(NULL);
        return;
    }
    vSemaphoreDelete(ctx->start_gate);
    ctx->start_gate = NULL;
    uart_bridge_logf("STT-REC: ring bytes=%u free=%lu largest=%lu",
                     (unsigned)ctx->ring.capacity,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    memory_plan_log("stt-ring");
    uint8_t destination[AUDIO_PRODUCT_PCM_BYTES];
    size_t length = 0U;
    ctx->capture_call_us = esp_timer_get_time();
    audio_afe_capture_info_t afe_info;
    unsigned capture_ms = ctx->followup
        ? ctx->no_speech_limit_ms + ykv_stt_budget_ms(ctx->budget_wav_bytes)
        : ykv_stt_budget_ms(ctx->budget_wav_bytes);
    if (capture_ms > 3600000U) capture_ms = 3600000U;
    const esp_err_t capture = audio_product_capture_afe_pcm(
        destination, &length, sizeof(destination), capture_ms,
        &s_record_stop, stt_record_block, ctx, &afe_info);
    /* A burst that never reached the voiced-span threshold must be treated as
     * silence even though the transient speech bit may be set. */
    if (ctx->followup && ctx->ended == STT_RECORD_END_NO_SPEECH && !ctx->abort) {
        ctx->speech = false;
    }
    const bool no_speech = capture == ESP_OK &&
                           ctx->ended == STT_RECORD_END_NO_SPEECH &&
                           !s_record_stop_requested && !s_record_stop &&
                           ctx->budget_exhausted == false;
    const bool stopped_by_user = capture == ESP_OK && s_record_stop_requested;
    const bool too_short = capture == ESP_OK && !no_speech &&
                            !stopped_by_user &&
                            ctx->captured < STT_RECORD_MIN_SEND_BYTES;
    const char *error = NULL;
    if (capture != ESP_OK) {
        error = capture == ESP_ERR_INVALID_STATE ? "audio_unavailable"
                                                 : "capture_failed";
    } else if (too_short) {
        error = "too_short";
    }
    uart_bridge_logf(
        "STT-REC: ms=%u captured=%u peak=%d level_max=%d noise=%d speech=%u "
        "dropped=%u ended=%d result=%d silence=%u afe_vad_blocks=%u",
        (unsigned)(ctx->captured / STT_RECORD_BYTES_PER_MS),
        (unsigned)(ctx->captured - ctx->trimmed), ctx->peak, ctx->max_level, ctx->noise,
        ctx->speech ? 1U : 0U, (unsigned)ctx->dropped, (int)ctx->ended,
        (int)capture, ctx->silence_limit_ms,
        (unsigned)afe_info.vad_speech_blocks);
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_record.captured = ctx->captured - ctx->trimmed;
    s_record.elapsed_ms = ctx->captured / STT_RECORD_BYTES_PER_MS;
    s_record.dropped = ctx->dropped;
    s_record.speech = ctx->speech;
    /* A silent (no-speech) or user-stopped capture is a normal end for every
     * start mode, not an error: no provider call, no red LED, and the upload
     * worker returns the device to idle/wake listening. */
    ctx->local_close = capture == ESP_OK && !ctx->capture_failed &&
                       (no_speech || stopped_by_user ||
                        (ctx->followup && !ctx->speech));
    if (ctx->local_close) {
        ctx->abort = true;
        s_record.error = NULL;
        s_record.no_speech = true;
        s_record.state = STT_RECORD_CLOSING;
        ctx->ended = STT_RECORD_END_NO_SPEECH;
        status_led_set_listening(false);
    } else if (error != NULL) {
        /* A failed capture must never be downgraded to a silent timeout. */
        ctx->capture_failed = true;
        s_record.error = error;
        text_release(&s_record.text);
        s_record.state = STT_RECORD_FAILED;
        status_led_report_error();
    } else if (!ctx->abort) {
        s_record.state = STT_RECORD_TRANSCRIBING;
        /* Speech capture ended and the STT/LLM/TTS chain owns the turn:
         * rainbow pulse starts here and continues through TTS playback end
         * until the follow-up listening window or a silent turn close. */
        status_led_set_processing(true);
    }
    (void)xSemaphoreGive(s_record_lock);
    /* The capture has released the I2S device. While the upload is sent to
     * STT (and then the LLM/TTS chain runs) the thinking prompt fades in and
     * loops on the speaker; it fades out as soon as the TTS answer is ready
     * to play. Starting it here, before `done` wakes the uploader, means the
     * prompt and the STT request run in parallel. */
    if (error == NULL && !ctx->abort) {
        const esp_err_t think = ykv_thinking_start();
        if (think != ESP_OK) {
            uart_bridge_logf("THINK: start failed result=%d", (int)think);
        }
    }
    ctx->done = true;
    if (error != NULL) {
        ctx->abort = true;
        s_record_stop = true;
    }
    (void)xSemaphoreGive(ctx->capture_done);
    vTaskDelete(NULL);
}

static void stt_test_ready_refresh(bool allow_insecure_http)
{
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    bool ready = false;
    if (config != NULL) {
        ykv_llm_test_defaults(config);
        ready = ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, config,
                                            NULL) == YKV_LLM_TEST_STORE_OK &&
                ykv_stt_test_config_valid(config, allow_insecure_http);
        ykv_llm_test_wipe(config);
        free(config);
    }
    if (s_record_lock != NULL) {
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        s_stt_ready = ready;
        s_stt_ready_known = config != NULL;
        (void)xSemaphoreGive(s_record_lock);
    }
}

/* The caller holds s_record_lock. A follow-up reuses the predecessor's
 * worker-busy ownership; only its final status reader / completion path can
 * transfer that ownership to a new capture worker. */
static stt_start_result_t stt_record_start_locked(stt_start_mode_t mode)
{
    const bool followup = mode == STT_START_FOLLOWUP;
    const bool handoff = followup && s_followup_reserved &&
        s_record_worker_busy && s_record.state == STT_RECORD_DONE &&
        s_pipeline.state == PIPELINE_DONE && s_status_readers == 0U &&
        !s_portal_exclusive;
    const bool busy = s_record_worker_busy || s_status_readers != 0U ||
        s_record.state == STT_RECORD_CAPTURING ||
        s_record.state == STT_RECORD_TRANSCRIBING ||
        s_pipeline.state == PIPELINE_LLM ||
        s_pipeline.state == PIPELINE_TTS || s_portal_exclusive;
    if (followup) {
        uart_bridge_logf("FOLLOWUP: entry handoff=%u busy=%u record=%d pipeline=%d "
                         "reserved=%u worker=%u readers=%u exclusive=%u turnbusy=%u",
                         handoff ? 1U : 0U, busy ? 1U : 0U,
                         (int)s_record.state, (int)s_pipeline.state,
                         s_followup_reserved ? 1U : 0U,
                         s_record_worker_busy ? 1U : 0U, s_status_readers,
                         s_portal_exclusive ? 1U : 0U, turn_is_busy() ? 1U : 0U);
    }
    if ((!handoff && (busy || followup)) || turn_is_busy()) return STT_START_BUSY;
    if (mode == STT_START_WAKE && (!s_stt_ready || !s_stt_ready_known)) {
        return STT_START_NOT_CONFIGURED;
    }
    /* Cached under s_record_lock; do not take s_lock in the opposite order. */
    const bool allow = s_allow_insecure;
    ykv_llm_test_config_t *config = (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) return STT_START_MEMORY;
    ykv_llm_test_defaults(config);
    if (followup) uart_bridge_logf("FOLLOWUP: config-load start");
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, config, NULL);
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_stt_test_config_valid(config, allow)) {
        ykv_llm_test_wipe(config);
        free(config);
        s_stt_ready = false;
        s_stt_ready_known = true;
        return STT_START_NOT_CONFIGURED;
    }
    stt_capture_t *ctx = (stt_capture_t *)calloc(1U, sizeof(*ctx));
    if (ctx == NULL) {
        ykv_llm_test_wipe(config);
        free(config);
        return STT_START_MEMORY;
    }
    ctx->config = config;
    ctx->allow_insecure = allow;
    ctx->start_gate = xSemaphoreCreateBinary();
    if (ctx->start_gate == NULL) {
        ykv_llm_test_wipe(config);
        free(config);
        free(ctx);
        return STT_START_MEMORY;
    }
    ctx->from_wake = mode == STT_START_WAKE;
    ctx->followup = followup;
    ctx->noise = STT_RECORD_NOISE_START;
    ctx->silence_limit_ms = ykv_llm_test_silence_ms(config);
    /* Initial and recurring turns share one no-speech timeout. No setting from
     * a previous configuration can disable or shorten the next-turn listener. */
    ctx->no_speech_limit_ms = STT_RECORD_NO_SPEECH_MS;
    if (followup) {
        uart_bridge_logf("FOLLOWUP: settings silence=%u window=%u shared_initial=%u",
                         ctx->silence_limit_ms, ctx->no_speech_limit_ms, 1U);
    }
    /* Reset before task creation, but do not let either new task run until the
     * whole new-turn publication below is complete and start_gate is given. */
    s_record_stop = false;
    s_record_stop_requested = false;
    s_turn_abort = false;
    if (followup) uart_bridge_logf("FOLLOWUP: task-create start");
    if (xTaskCreatePinnedToCore(stt_record_worker, "stt_rec",
                                STT_RECORD_TASK_STACK, ctx,
                                STT_RECORD_TASK_PRIORITY, NULL,
                                STT_RECORD_TASK_CORE) != pdPASS) {
        ykv_llm_test_wipe(config);
        free(config);
        vSemaphoreDelete(ctx->start_gate);
        free(ctx);
        /* A declined handoff preserves the completed transcript and answer. */
        return STT_START_MEMORY;
    }
    /* Publish no new result until task creation has succeeded. The handoff's
     * busy ownership is inherited, not dropped and reacquired here. */
    s_stt_ready = true;
    s_stt_ready_known = true;
    s_record_worker_busy = true;
    s_followup_reserved = false;
    s_record.state = STT_RECORD_CAPTURING;
    s_record.captured = 0U;
    s_record.elapsed_ms = 0U;
    s_record.dropped = 0U;
    s_record.speech = false;
    s_record.followup = followup;
    /* Wait for the wake chime before showing the listening indication: the
     * wake tone task owns the speaker until its playback teardown. */
    status_led_set_listening(!ctx->from_wake);
    s_record.max_ms = 0U;
    s_record.budget_wav_bytes = 0U;
    s_record.no_speech = false;
    s_record.upstream_status = 0;
    s_record.error = NULL;
    text_release(&s_record.text);
    s_pipeline.state = PIPELINE_IDLE;
    s_pipeline.failed_at = PIPELINE_IDLE;
    s_pipeline.error = NULL;
    s_pipeline.error_status = 0;
    s_pipeline.llm_status = 0;
    s_pipeline.tts_status = 0;
    s_pipeline.bytes = 0U;
    s_pipeline.samples = 0U;
    text_release(&s_pipeline.answer);
    xSemaphoreGive(ctx->start_gate);
    return STT_START_OK;
}

static volatile bool s_stt_starting;

static stt_start_result_t stt_record_start_common(stt_start_mode_t mode)
{
    if (!wifi_mgmt_sta_connected()) return STT_START_STA_DOWN;
    /* Suppress main-loop wake re-enable across the disable-to-busy window:
     * otherwise the 25 ms main loop can recreate a wake AFE session right
     * after wake_set_enabled(false) returns and before the STT worker is
     * published as busy, leaving the HTTP handler stuck in wake disable. */
    s_stt_starting = true;
    /* Release the wake AFE + WakeNet session before creating the STT worker:
     * its 12 KiB task stack needs internal RAM that the active listener may
     * still hold. From the wake task itself s_audio_active is already false,
     * so this only clears s_enabled and does not block. */
    wake_set_enabled(false);
    if (s_record_lock == NULL) {
        s_stt_starting = false;
        return STT_START_MEMORY;
    }
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const stt_start_result_t result = stt_record_start_locked(mode);
    if (mode == STT_START_FOLLOWUP && result != STT_START_OK) {
        stt_record_end_locked(false);
        status_led_set_listening(false);
        status_led_set_processing(false);
    }
    if (result == STT_START_OK && mode == STT_START_WAKE) {
        /* An accepted wake clears a transient error latch as before. */
        status_led_clear_error_events();
    }
    (void)xSemaphoreGive(s_record_lock);
    s_stt_starting = false;
    if (result == STT_START_OK) wake_set_enabled(false);
    return result;
}

static bool stt_record_try_followup_locked(void)
{
    /* A final status response commits the reservation to its releasing
     * handler; cancellation recorded before that point prevents the handoff. */
    if (s_handoff_cancel) {
        /* A final status reader may be the only owner left after pipeline
         * completion. Drop the reservation and chain-busy ownership, while
         * preserving the last completed transcript and answer for the UI. */
        stt_record_end_locked(false);
        status_led_set_listening(false);
        status_led_set_processing(false);
        s_handoff_cancel = false;
        return false;
    }
    if (!s_followup_reserved || !s_record_worker_busy) return false;
    /* A delayed status response owns stable result pointers, not a reason to
     * silently discard the already-earned follow-up window. Its final reader
     * retries this handoff; until then worker-busy ownership remains held. */
    if (s_status_readers != 0U) return false;
    if (!wifi_mgmt_sta_connected()) {
        stt_record_end_locked(false);
        status_led_set_listening(false);
        status_led_set_processing(false);
        return false;
    }
    const stt_start_result_t result = stt_record_start_locked(STT_START_FOLLOWUP);
    if (result != STT_START_OK) {
        stt_record_end_locked(false);
        status_led_set_listening(false);
        status_led_set_processing(false);
        uart_bridge_logf("FOLLOWUP: start declined result=%d", (int)result);
        return false;
    }
    uart_bridge_logf("FOLLOWUP: accepted playback-to-task_ms=%u",
                     (unsigned)((esp_timer_get_time() - s_followup_requested_us) / 1000));
    return true;
}

bool portal_wake_record_start(void)
{
    return stt_record_start_common(STT_START_WAKE) == STT_START_OK;
}

bool portal_wake_allowed(void)
{
    if (s_record_lock == NULL) return false;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const bool allowed = s_stt_ready && s_stt_ready_known &&
                         !s_stt_starting &&
                         !s_record_worker_busy && s_status_readers == 0U &&
                         s_record.state != STT_RECORD_CAPTURING &&
                         s_record.state != STT_RECORD_TRANSCRIBING &&
                         s_pipeline.state != PIPELINE_LLM &&
                         s_pipeline.state != PIPELINE_TTS &&
                         !s_portal_exclusive;
    (void)xSemaphoreGive(s_record_lock);
    return allowed;
}

static esp_err_t stt_test_record_start_post(httpd_req_t *request)
{
    switch (stt_record_start_common(STT_START_INITIAL)) {
    case STT_START_OK:
        break;
    case STT_START_STA_DOWN:
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    case STT_START_BUSY:
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    case STT_START_NOT_CONFIGURED:
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    case STT_START_MEMORY:
    default:
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    char json[128];
    (void)snprintf(json, sizeof(json),
                   "{\"ok\":true,\"state\":\"capturing\",\"max_ms\":0,"
                   "\"budget_bytes\":%u}",
                   (unsigned)ykv_stt_budget_wav_bytes(
                       heap_caps_get_free_size(MALLOC_CAP_8BIT)));
    return send_json(request, "202 Accepted", json);
}

static esp_err_t stt_test_record_stop_post(httpd_req_t *request)
{
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const stt_record_state_t state = s_record.state;
    const bool pending = state == STT_RECORD_DONE && s_followup_reserved;
    if (state == STT_RECORD_CAPTURING) {
        s_record_stop_requested = true;
        s_record_stop = true;
    }
    if (pending && s_status_readers != 0U) {
        s_handoff_cancel = true;
    } else if (pending) {
        /* No final reader can retire this reservation later. */
        stt_record_end_locked(false);
    }
    (void)xSemaphoreGive(s_record_lock);
    if (state != STT_RECORD_CAPTURING && !pending) {
        return send_json(request, "409 Conflict", "{\"error\":\"not_recording\"}");
    }
    return send_json(request, "202 Accepted", "{\"ok\":true,\"state\":\"stopping\"}");
}

bool portal_pipeline_busy(void)
{
    if (s_record_lock == NULL) return false;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    const bool busy = s_portal_exclusive || s_record_worker_busy ||
                      s_status_readers != 0U ||
                      s_record.state == STT_RECORD_CAPTURING ||
                      s_record.state == STT_RECORD_TRANSCRIBING ||
                      s_pipeline.state == PIPELINE_LLM ||
                      s_pipeline.state == PIPELINE_TTS;
    (void)xSemaphoreGive(s_record_lock);
    return busy;
}

bool portal_airplay_wake_poll(void)
{
    if (!wake_airplay_take_detected()) return false;
    /* An AirPlay-time wake leaves the separate AirPlay listener immediately:
     * the AirPlay task must yield the audio session before the STT worker can
     * play the chime and open the microphone AFE. */
    wake_airplay_stop();
    uart_bridge_logf("AIRPLAY-WAKE Alexa detected; parking session for command");
    airplay_park();
    s_airplay_pause_next = true;
    if (!portal_wake_record_start()) {
        s_airplay_pause_next = false;
        uart_bridge_logf("AIRPLAY-WAKE recording start refused; resuming session");
        airplay_resume();
        return false;
    }
    return true;
}

/* OTA firmware upload. The application image embeds the selected WakeNet
 * model, so a successful application OTA updates firmware and wake model
 * together. The upload body is streamed in 4 KiB chunks to the passive OTA
 * slot; it is never buffered in RAM. */
#define PORTAL_OTA_CHUNK_BYTES 4096U
#define PORTAL_OTA_RESTART_DELAY_MS 1500U

static volatile bool s_ota_restart_requested;
static volatile TickType_t s_ota_restart_at;

static bool portal_ota_restart_requested(void)
{
    return s_ota_restart_requested;
}

/* The HTTP worker only arms the OTA restart flag. Main polls this helper so
 * the HTTP response has time to drain; no reset happens inside the handler.
 * Returns true once the deferred restart may run; main then restarts. */
bool portal_ota_take_restart(void)
{
    if (!s_ota_restart_requested) return false;
    if (s_ota_restart_at == 0) {
        s_ota_restart_at = xTaskGetTickCount();
        if (s_ota_restart_at == 0) s_ota_restart_at = 1;
        return false;
    }
    const TickType_t elapsed = xTaskGetTickCount() - s_ota_restart_at;
    if (elapsed < (TickType_t)pdMS_TO_TICKS(PORTAL_OTA_RESTART_DELAY_MS)) {
        return false;
    }
    s_ota_restart_requested = false;
    return true;
}

static esp_err_t ota_status_get(httpd_req_t *request)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    const esp_partition_t *last_invalid = esp_ota_get_last_invalid_partition();
    const esp_app_desc_t *description = esp_app_get_description();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (running != NULL) (void)esp_ota_get_state_partition(running, &state);
    char json[384];
    if (!ykv_ota_status_json(
            json, sizeof(json),
            running != NULL ? running->label : "none",
            description != NULL ? description->version : "",
            next != NULL ? next->label : "none",
            next != NULL ? (size_t)next->size : 0U,
            ykv_ota_state_name((unsigned)state),
            state == ESP_OTA_IMG_PENDING_VERIFY,
            esp_ota_check_rollback_is_possible(),
            last_invalid != NULL ? last_invalid->label : NULL)) {
        return send_json(request, "503 Service Unavailable",
                         "{\"error\":\"serialization\"}");
    }
    return send_json(request, "200 OK", json);
}

static esp_err_t ota_post(httpd_req_t *request)
{
    char content_type[64];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", content_type,
                                    sizeof(content_type)) != ESP_OK ||
        !ykv_ota_content_type_valid(content_type)) {
        return send_json(request, "415 Unsupported Media Type",
                         "{\"error\":\"invalid_content_type\"}");
    }
    if (request->content_len == 0U) {
        return send_json(request, "411 Length Required",
                         "{\"error\":\"empty_body\"}");
    }
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t running_state = ESP_OTA_IMG_UNDEFINED;
    if (running != NULL) {
        (void)esp_ota_get_state_partition(running, &running_state);
    }
    if (running_state == ESP_OTA_IMG_PENDING_VERIFY) {
        return send_json(request, "409 Conflict",
                         "{\"error\":\"pending_verify\"}");
    }
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (target == NULL) {
        return send_json(request, "503 Service Unavailable",
                         "{\"error\":\"no_ota_slot\"}");
    }
    if (!ykv_ota_image_size_valid((size_t)request->content_len,
                                  (size_t)target->size)) {
        return send_json(request, "413 Content Too Large",
                         "{\"error\":\"too_large\"}");
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!portal_exclusive_begin()) {
        const bool pipeline = portal_pipeline_busy();
        (void)xSemaphoreGive(s_lock);
        return send_json(request, "409 Conflict",
                         pipeline ? "{\"error\":\"busy\"}"
                                  : "{\"error\":\"turn_busy\"}");
    }
    esp_err_t result = ESP_OK;
    const char *reason = NULL;
    char *chunk = (char *)malloc(PORTAL_OTA_CHUNK_BYTES);
    esp_ota_handle_t handle = 0U;
    bool began = false;
    bool completed = false;
    size_t received_total = 0U;
    if (chunk == NULL) {
        result = ESP_ERR_NO_MEM;
        reason = "memory";
    } else {
        result = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle);
        if (result == ESP_OK) {
            began = true;
        } else {
            reason = result == ESP_ERR_OTA_ROLLBACK_INVALID_STATE
                         ? "pending_verify"
                     : result == ESP_ERR_NO_MEM ? "memory"
                                              : "ota_begin_failed";
        }
    }
    unsigned timeouts = 0U;
    while (result == ESP_OK && received_total < (size_t)request->content_len) {
        size_t wanted = (size_t)request->content_len - received_total;
        if (wanted > PORTAL_OTA_CHUNK_BYTES) wanted = PORTAL_OTA_CHUNK_BYTES;
        const int received = httpd_req_recv(request, chunk, wanted);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 3U) {
                result = ESP_FAIL;
                reason = "short_body";
                break;
            }
            continue;
        }
        if (received <= 0) {
            result = ESP_FAIL;
            reason = "short_body";
            break;
        }
        timeouts = 0U;
        result = esp_ota_write(handle, chunk, (size_t)received);
        if (result != ESP_OK) {
            reason = result == ESP_ERR_OTA_VALIDATE_FAILED
                         ? "invalid_image"
                     : result == ESP_ERR_NO_MEM ? "memory"
                                              : "ota_write_failed";
            break;
        }
        received_total += (size_t)received;
    }
    if (result == ESP_OK && received_total != (size_t)request->content_len) {
        result = ESP_FAIL;
        reason = "short_body";
    }
    if (result == ESP_OK) {
        result = esp_ota_end(handle);
        completed = true; /* esp_ota_end frees the handle regardless of result. */
        if (result != ESP_OK) {
            reason = result == ESP_ERR_OTA_VALIDATE_FAILED
                         ? "invalid_image"
                         : "ota_failed";
        } else {
            result = esp_ota_set_boot_partition(target);
            if (result != ESP_OK) {
                reason = result == ESP_ERR_OTA_VALIDATE_FAILED
                             ? "invalid_image"
                             : "ota_set_boot_failed";
            }
        }
    }
    if (began && !completed) (void)esp_ota_abort(handle);
    if (chunk != NULL) {
        /* The 4 KiB working buffer holds only firmware bytes; release it. */
        free(chunk);
    }
    if (result != ESP_OK) {
        portal_exclusive_release();
        (void)xSemaphoreGive(s_lock);
        char status[48];
        const char *http_status = "500 Internal Server Error";
        if (reason != NULL && strcmp(reason, "invalid_image") == 0) {
            http_status = "400 Bad Request";
        } else if (reason != NULL && strcmp(reason, "short_body") == 0) {
            http_status = "400 Bad Request";
        } else if (reason != NULL && strcmp(reason, "memory") == 0) {
            http_status = "503 Service Unavailable";
        } else if (reason != NULL && strcmp(reason, "pending_verify") == 0) {
            http_status = "409 Conflict";
        }
        (void)snprintf(status, sizeof(status), "{\"error\":\"%s\"}",
                       reason != NULL ? reason : "ota_failed");
        return send_json(request, http_status, status);
    }
    s_restart_pending_published = true;
    s_ota_restart_requested = true;
    s_ota_restart_at = 0;
    char response[160];
    (void)snprintf(response, sizeof(response),
                   "{\"saved\":true,\"slot\":\"%s\",\"bytes\":%lu,\"restart\":true}",
                   target->label, (unsigned long)received_total);
    portal_exclusive_release();
    (void)xSemaphoreGive(s_lock);
    return send_json(request, "200 OK", response);
}

static esp_err_t stt_test_record_status_get(httpd_req_t *request)
{
    const char *text_source = "";
    const char *answer_source = "";
    size_t text_length = 0U;
    size_t answer_length = 0U;
    stt_record_state_t state;
    unsigned captured = 0U, elapsed_ms = 0U, dropped = 0U;
    bool speech = false, thinking = false, followup = false;
    unsigned think_level = 0U;
    int upstream_status = 0, error_status = 0, llm_status = 0, tts_status = 0;
    const char *error = NULL, *pipeline_error = NULL;
    pipeline_state_t pipeline_state, failed_at;
    unsigned bytes = 0U, samples = 0U;
    unsigned max_ms = 0U, budget_wav_bytes = 0U;
    bool no_speech = false;
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    state = s_record.state;
    captured = s_record.captured;
    elapsed_ms = s_record.elapsed_ms;
    dropped = s_record.dropped;
    speech = s_record.speech;
    followup = s_record.followup;
    max_ms = s_record.max_ms;
    budget_wav_bytes = s_record.budget_wav_bytes;
    no_speech = s_record.no_speech;
    upstream_status = s_record.upstream_status;
    error = s_record.error;
    pipeline_state = s_pipeline.state;
    failed_at = s_pipeline.failed_at;
    pipeline_error = s_pipeline.error;
    error_status = s_pipeline.error_status;
    llm_status = s_pipeline.llm_status;
    tts_status = s_pipeline.tts_status;
    bytes = s_pipeline.bytes;
    samples = s_pipeline.samples;
    thinking = ykv_thinking_active();
    think_level = ykv_thinking_level();
    if (state == STT_RECORD_DONE) {
        /* Transcript and answer are heap-owned and only replaced by a new
         * recording start (a serialized HTTP handler) or by the pipeline
         * before PIPELINE_TTS is published. Stream those stable buffers
         * directly without copying them while TLS is running. */
        if (s_record.text != NULL) text_source = s_record.text;
        if (s_pipeline.answer != NULL) answer_source = s_pipeline.answer;
        text_length = strlen(text_source);
        answer_length = strlen(answer_source);
        ++s_status_readers;
    }
    (void)xSemaphoreGive(s_record_lock);

    if (state == STT_RECORD_DONE) {
        /* Stream the JSON status with one small stack chunk buffer so polling
         * during the LLM/TTS chain allocates nothing and cannot fail with a
         * status-poll "memory" error. Field names and escaping are unchanged. */
        safe_headers(request);
        (void)httpd_resp_set_type(request, "application/json");
        (void)httpd_resp_set_status(request, "200 OK");
        char chunk[512];
        size_t used = 0U;
        bool failed = false;
        int header = 0;
        if (pipeline_state == PIPELINE_LLM || pipeline_state == PIPELINE_TTS) {
            header = snprintf(
                chunk, sizeof(chunk),
                "{\"state\":\"pipeline\",\"ok\":true,\"stage\":\"%s\","
                "\"status\":%d,\"ms\":%u,\"text\":\"",
                pipeline_state_name(pipeline_state), upstream_status,
                captured / STT_RECORD_BYTES_PER_MS);
        } else if (pipeline_state == PIPELINE_FAILED) {
            header = snprintf(
                chunk, sizeof(chunk),
                "{\"state\":\"error\",\"ok\":false,\"error\":\"%s\","
                "\"stage\":\"%s\",\"status\":%d,\"ms\":%u,\"text\":\"",
                pipeline_error != NULL ? pipeline_error : "request_failed",
                failed_at == PIPELINE_LLM ? "llm" : "tts", error_status,
                captured / STT_RECORD_BYTES_PER_MS);
        } else {
            header = snprintf(
                chunk, sizeof(chunk),
                "{\"state\":\"done\",\"ok\":true,\"status\":%d,\"ms\":%u,"
                "\"text\":\"",
                upstream_status, captured / STT_RECORD_BYTES_PER_MS);
        }
        if (header < 0 || (size_t)header >= sizeof(chunk)) {
            failed = true;
        } else {
            used = (size_t)header;
        }
        for (size_t pass = 0U; pass < 2U && !failed; ++pass) {
            if (pass == 1U) {
                if (used != 0U && httpd_resp_send_chunk(request, chunk,
                                                        (ssize_t)used) != ESP_OK) {
                    failed = true;
                    break;
                }
                used = 0U;
                static const char answer_label[] = "\",\"answer\":\"";
                if (httpd_resp_send_chunk(request, answer_label,
                                          (ssize_t)(sizeof(answer_label) - 1U)) != ESP_OK) {
                    failed = true;
                    break;
                }
            }
            const char *value = pass == 0U ? text_source : answer_source;
            const size_t length = pass == 0U ? text_length : answer_length;
            for (size_t i = 0U; i < length && !failed; ++i) {
                const unsigned char c = (unsigned char)value[i];
                const size_t need = (c == '"' || c == '\\') ? 2U
                    : (c < 0x20U || c == 0x7fU) ? 6U : 1U;
                if (used + need >= sizeof(chunk)) {
                    if (httpd_resp_send_chunk(request, chunk, (ssize_t)used) != ESP_OK) {
                        failed = true;
                        break;
                    }
                    used = 0U;
                }
                if (c == '"' || c == '\\') {
                    chunk[used++] = '\\';
                    chunk[used++] = (char)c;
                } else if (c < 0x20U || c == 0x7fU) {
                    used += (size_t)snprintf(chunk + used, sizeof(chunk) - used,
                                             "\\u%04x", c);
                } else {
                    chunk[used++] = (char)c;
                }
            }
        }
        if (!failed && used > sizeof(chunk) - 160U) {
            if (httpd_resp_send_chunk(request, chunk, (ssize_t)used) != ESP_OK) {
                failed = true;
            }
            used = 0U;
        }
        if (!failed) {
            int tail = 0;
            if (pipeline_state == PIPELINE_LLM || pipeline_state == PIPELINE_TTS) {
                tail = snprintf(chunk + used, sizeof(chunk) - used,
                                "\",\"thinking\":%s,\"think_level\":%u}",
                                thinking ? "true" : "false", think_level);
            } else if (pipeline_state == PIPELINE_FAILED) {
                tail = snprintf(chunk + used, sizeof(chunk) - used, "\"}");
            } else {
                tail = snprintf(chunk + used, sizeof(chunk) - used,
                                "\",\"llm_status\":%d,\"tts_status\":%d,"
                                "\"bytes\":%u,\"samples\":%u}",
                                llm_status, tts_status, bytes, samples);
            }
            if (tail < 0 || (size_t)tail >= sizeof(chunk) - used) {
                failed = true;
            } else {
                used += (size_t)tail;
                if (httpd_resp_send_chunk(request, chunk, (ssize_t)used) != ESP_OK) {
                    failed = true;
                }
            }
        }
        if (!failed) {
            (void)httpd_resp_send_chunk(request, NULL, 0);
        }
        (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
        if (s_status_readers > 0U) --s_status_readers;
        if (s_status_readers == 0U && s_followup_reserved) {
            (void)stt_record_try_followup_locked();
        }
        /* A DONE reader only borrowed result pointers. Every other state,
         * including a live follow-up capture, did not borrow anything. No
         * poll may release the chain's worker or reservation ownership. */
        (void)xSemaphoreGive(s_record_lock);
        return failed ? ESP_FAIL : ESP_OK;
    }
    char json[256];
    if (state == STT_RECORD_FAILED) {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"error\",\"ok\":false,\"error\":\"%s\",\"status\":%d,\"ms\":%u}",
                       error != NULL ? error : "request_failed", upstream_status,
                       captured / STT_RECORD_BYTES_PER_MS);
    } else if (state == STT_RECORD_CAPTURING) {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"capturing\",\"ok\":true,\"max_ms\":%u,"
                       "\"budget_bytes\":%u,\"elapsed_ms\":%u,\"speech\":%s,"
                       "\"dropped\":%u,\"followup\":%s}", max_ms,
                       budget_wav_bytes, elapsed_ms,
                       speech ? "true" : "false", dropped,
                       followup ? "true" : "false");
    } else if (state == STT_RECORD_CLOSING) {
        /* Normal silent/timeout close on every start mode: informational, not
         * an error; no red LED and no provider request. */
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"idle\",\"ok\":true,\"no_speech\":%s,"
                       "\"ms\":%u,\"captured\":0}",
                       no_speech ? "true" : "false",
                       captured / STT_RECORD_BYTES_PER_MS);
    } else if (state == STT_RECORD_TRANSCRIBING) {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"transcribing\",\"ok\":true,\"ms\":%u,\"captured\":%u,"
                       "\"thinking\":%s,\"think_level\":%u}",
                       captured / STT_RECORD_BYTES_PER_MS, captured,
                       thinking ? "true" : "false", think_level);
    } else {
        (void)snprintf(json, sizeof(json),
                       "{\"state\":\"idle\",\"ok\":true,\"ms\":0,\"captured\":0}");
    }
    return send_json(request, "200 OK", json);
}

#define TTS_PLAY_MAX_BYTES (8U * 1024U * 1024U)
#define TTS_PLAY_RX_CHUNK 4096U
/* S3 N16R8 has 8 MiB PSRAM; keep a deep CPU-only jitter buffer there so an
 * upload/provider/Wi-Fi pause cannot drain the playback ring. Internal-RAM
 * candidates still fall back to the previous 32-96 KiB sizes. */
#define TTS_PLAY_PREFERRED_RING_BYTES (2U * 1024U * 1024U)
#define TTS_PLAY_PRIME_BYTES 8192U
#define TTS_PLAY_MIN_RING_BYTES 32768U
/* Leave room for the 4 KiB RX chunk, 5 KiB decode stack and allocator/HTTP
 * overhead when choosing a ring that fits the current largest free block. */
#define TTS_PLAY_HEAP_RESERVE_BYTES 8192U
#define TTS_PLAY_TASK_STACK 5120U

typedef struct {
    bool started;
    esp_err_t error;
} hw_playback_t;

typedef struct {
    ykv_wav_stream_t stream;
    uint8_t *decode;
    uint32_t total;
    size_t ring_capacity;
    uint16_t gain_percent;
    hw_playback_t playback;
    StreamBufferHandle_t ring;
    /* Static stream-buffer control block + caller-owned storage. The storage
     * comes from PSRAM when available so internal-RAM fragmentation after
     * Wi-Fi/TLS/WakeNet cannot fail playback with 503 "memory". */
    StaticStreamBuffer_t ring_static;
    uint8_t *ring_storage;
    bool ring_in_psram;
    SemaphoreHandle_t done;
    volatile bool stop;
    volatile bool failed;
    bool stream_ok;
    esp_err_t finish_error;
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
 * The PSRAM-backed raw ring (up to 2 MiB, ~43 s of 24 kHz mono PCM16) absorbs
 * upload/TCP retransmit stalls far beyond the old ~1 s cushion. */
static bool portal_audio_abort_check(void);

static void tts_play_decode_task(void *argument)
{
    tts_play_ctx_t *ctx = (tts_play_ctx_t *)argument;
    uint8_t raw[2048];
    uint32_t consumed = 0U;
    /* Start once a short initial cushion has arrived; the ring keeps filling
     * behind playback instead of waiting for the whole buffer (which would
     * delay a large upload by many seconds). Short files start at EOF. */
    const size_t prime = (size_t)ctx->total < TTS_PLAY_PRIME_BYTES
                             ? (size_t)ctx->total : TTS_PLAY_PRIME_BYTES;
    while (!ctx->stop && !portal_audio_abort_check() &&
           xStreamBufferBytesAvailable(ctx->ring) < prime) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    while (!ctx->stop && !portal_audio_abort_check() && consumed < ctx->total) {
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
    /* audio_playback_start() runs in this task (via hw_audio_sink), so the
     * matching audio_playback_finish() must run here too to release the
     * session mutex in the task that acquired it. */
    if (ctx->playback.started) ctx->finish_error = audio_playback_finish();
    xSemaphoreGive(ctx->done);
    vTaskDelete(NULL);
}


/* ---- Device-side STT -> LLM -> TTS -> Voice HAT pipeline ------------------ */

/* The streamed pipeline answer is decoded and played on a dedicated real-time
 * task, exactly like the manual TTS player: the upload/network task only fills
 * a raw ring (provider WAV bytes) while the decode task paces I2S writes. The
 * ring absorbs network/socket stalls so the TX DMA is not starved, and the
 * start/finish pair runs in this one task, preserving audio_playback_* lock
 * ownership. */
#define PIPELINE_TTS_RX_CHUNK 4096U
#define PIPELINE_TTS_TASK_STACK 5120U
/* The playback ring is a chain of independent blocks instead of one contiguous
 * stream buffer. It prefers PSRAM (16 KiB blocks, up to 128 = 2 MiB, ~43 s of
 * 24 kHz mono PCM16) with a 256 KiB PSRAM reserve, so Wi-Fi/provider pauses far
 * longer than the old ~1 s cushion do not reach the decoder. Without PSRAM the
 * original internal-RAM 4 KiB blocks (4-24 blocks, 16-96 KiB) preserve the
 * previous fragmented-heap cushion and leave a 24 KiB reserve. */
#define PIPELINE_TTS_RING_BLOCK_BYTES 4096U
#define PIPELINE_TTS_RING_MAX_BLOCKS 24U
#define PIPELINE_TTS_RING_MIN_BLOCKS 4U
#define PIPELINE_TTS_HEAP_RESERVE_BYTES 24576U
/* S3 N16R8 has 8 MiB PSRAM: use 16 KiB blocks up to 2 MiB (128 blocks,
 * ~43 s at 24 kHz mono PCM16) from PSRAM first, leaving 256 KiB PSRAM reserve.
 * A segmented allocation keeps the ring independent of the largest free block.
 * Boards without PSRAM keep the original internal-RAM 4 KiB-block ring (up to
 * 96 KiB). */
#define PIPELINE_TTS_RING_PSRAM_BLOCK_BYTES 16384U
#define PIPELINE_TTS_RING_PSRAM_MAX_BLOCKS 128U
#define PIPELINE_TTS_PSRAM_RESERVE_BYTES (256U * 1024U)
/* Real-time answer decode/playback pacing. A 10 ms I2S block is only ~1330 us
 * at 48 kHz stereo; the TX pointer queue holds three 10 ms descriptors (30 ms)
 * beyond the active one. If this task is preempted for more than ~30 ms the
 * driver's output queue overflows (active on_send_q_ovf) and DMA starves,
 * cutting the spoken answer. FreeRTOS xTaskCreate leaves the task unpinned, so
 * it shared a core with the priority-18 lwIP/Wi-Fi work. Pin the pacer to the
 * application core (core 1, where Wi-Fi/lwIP do not run) and keep it above the
 * network tasks so only a brief interrupt can delay a write. */
#if defined(ESP_PLATFORM)
#define PIPELINE_TTS_TASK_CORE 1
#define PIPELINE_TTS_TASK_PRIO 19
#else
#define PIPELINE_TTS_TASK_CORE 0
#define PIPELINE_TTS_TASK_PRIO 18
#endif

typedef struct {
    bool started;
    esp_err_t error;
} pipeline_playback_t;

typedef struct {
    uint8_t *blocks[PIPELINE_TTS_RING_PSRAM_MAX_BLOCKS];
    size_t block_count;
    size_t block_bytes;
    size_t capacity;
    size_t used;
    size_t head_block;
    size_t head_used;
    size_t tail_block;
    size_t tail_used;
    bool in_psram;
    SemaphoreHandle_t lock;
} pipeline_ring_t;

static bool pipeline_ring_init(pipeline_ring_t *ring, size_t reserve)
{
    memset(ring, 0, sizeof(*ring));
    ring->lock = xSemaphoreCreateMutex();
    if (ring->lock == NULL) return false;
    /* Prefer a large PSRAM ring on S3 N16R8: 16 KiB blocks up to 128 blocks
     * (= 2 MiB, ~43 s of 24 kHz mono PCM16), keeping a 256 KiB PSRAM reserve. */
    const size_t psram_free = heap_caps_get_free_size(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (psram_free > PIPELINE_TTS_PSRAM_RESERVE_BYTES) {
        size_t blocks = (psram_free - PIPELINE_TTS_PSRAM_RESERVE_BYTES) /
                        PIPELINE_TTS_RING_PSRAM_BLOCK_BYTES;
        if (blocks > PIPELINE_TTS_RING_PSRAM_MAX_BLOCKS) {
            blocks = PIPELINE_TTS_RING_PSRAM_MAX_BLOCKS;
        }
        while (ring->block_count < blocks) {
            uint8_t *block = (uint8_t *)memory_plan_alloc(
                PIPELINE_TTS_RING_PSRAM_BLOCK_BYTES,
                MEMORY_PLAN_PSRAM_ONLY);
            if (block == NULL) break;
            ring->blocks[ring->block_count++] = block;
        }
        if (ring->block_count >= PIPELINE_TTS_RING_MIN_BLOCKS) {
            ring->block_bytes = PIPELINE_TTS_RING_PSRAM_BLOCK_BYTES;
            ring->in_psram = true;
            ring->capacity = ring->block_count * ring->block_bytes;
            return true;
        }
        for (size_t i = 0U; i < ring->block_count; ++i) {
            heap_caps_free(ring->blocks[i]);
            ring->blocks[i] = NULL;
        }
        ring->block_count = 0U;
    }
    /* No PSRAM (or too little left): keep the original internal-RAM segmented
     * 4 KiB-block ring, sized from free heap with the caller's reserve. */
    const size_t free_bytes = heap_caps_get_free_size(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (free_bytes <= reserve) {
        vSemaphoreDelete(ring->lock);
        ring->lock = NULL;
        return false;
    }
    size_t blocks = (free_bytes - reserve) / PIPELINE_TTS_RING_BLOCK_BYTES;
    if (blocks > PIPELINE_TTS_RING_MAX_BLOCKS) {
        blocks = PIPELINE_TTS_RING_MAX_BLOCKS;
    }
    if (blocks < PIPELINE_TTS_RING_MIN_BLOCKS) {
        blocks = PIPELINE_TTS_RING_MIN_BLOCKS;
    }
    while (ring->block_count < blocks) {
        uint8_t *block = (uint8_t *)memory_plan_alloc(
            PIPELINE_TTS_RING_BLOCK_BYTES, MEMORY_PLAN_INTERNAL_ONLY);
        if (block == NULL) break;
        ring->blocks[ring->block_count++] = block;
    }
    if (ring->block_count < PIPELINE_TTS_RING_MIN_BLOCKS) {
        for (size_t i = 0U; i < ring->block_count; ++i) {
            heap_caps_free(ring->blocks[i]);
            ring->blocks[i] = NULL;
        }
        ring->block_count = 0U;
        vSemaphoreDelete(ring->lock);
        ring->lock = NULL;
        return false;
    }
    ring->block_bytes = PIPELINE_TTS_RING_BLOCK_BYTES;
    ring->capacity = ring->block_count * ring->block_bytes;
    return true;
}

static void pipeline_ring_deinit(pipeline_ring_t *ring)
{
    for (size_t i = 0U; i < ring->block_count; ++i) {
        heap_caps_free(ring->blocks[i]);
        ring->blocks[i] = NULL;
    }
    if (ring->lock != NULL) vSemaphoreDelete(ring->lock);
    memset(ring, 0, sizeof(*ring));
}

static size_t pipeline_ring_available(pipeline_ring_t *ring)
{
    if (ring->lock == NULL) return 0U;
    (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
    const size_t used = ring->used;
    (void)xSemaphoreGive(ring->lock);
    return used;
}

static size_t pipeline_ring_send(pipeline_ring_t *ring, const uint8_t *data,
                                 size_t length, uint32_t timeout_ms)
{
    size_t sent = 0U;
    const int64_t started = esp_timer_get_time();
    while (sent < length) {
        (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
        const size_t space = ring->capacity - ring->used;
        size_t take = 0U;
        if (space > 0U) {
            take = length - sent;
            if (take > space) take = space;
            const size_t tail_left =
                ring->block_bytes - ring->tail_used;
            if (take > tail_left) take = tail_left;
            memcpy(ring->blocks[ring->tail_block] + ring->tail_used,
                   data + sent, take);
            ring->tail_used += take;
            if (ring->tail_used == ring->block_bytes) {
                ring->tail_used = 0U;
                ++ring->tail_block;
                if (ring->tail_block == ring->block_count) {
                    ring->tail_block = 0U;
                }
            }
            ring->used += take;
            sent += take;
        }
        (void)xSemaphoreGive(ring->lock);
        if (take != 0U) continue;
        const int64_t elapsed = (esp_timer_get_time() - started) / 1000;
        if (elapsed >= (int64_t)timeout_ms) break;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return sent;
}

static size_t pipeline_ring_receive(pipeline_ring_t *ring, uint8_t *data,
                                    size_t capacity, uint32_t timeout_ms)
{
    const int64_t started = esp_timer_get_time();
    for (;;) {
        (void)xSemaphoreTake(ring->lock, portMAX_DELAY);
        if (ring->used > 0U) {
            size_t take = capacity;
            if (take > ring->used) take = ring->used;
            const size_t head_left =
                ring->block_bytes - ring->head_used;
            if (take > head_left) take = head_left;
            memcpy(data, ring->blocks[ring->head_block] + ring->head_used,
                   take);
            ring->head_used += take;
            if (ring->head_used == ring->block_bytes) {
                ring->head_used = 0U;
                ++ring->head_block;
                if (ring->head_block == ring->block_count) {
                    ring->head_block = 0U;
                }
            }
            ring->used -= take;
            (void)xSemaphoreGive(ring->lock);
            return take;
        }
        (void)xSemaphoreGive(ring->lock);
        if (timeout_ms == 0U) return 0U;
        const int64_t elapsed = (esp_timer_get_time() - started) / 1000;
        if (elapsed >= (int64_t)timeout_ms) return 0U;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

typedef struct {
    pipeline_ring_t ring;
    size_t ring_capacity;
    SemaphoreHandle_t done;
    ykv_wav_stream_t stream;
    uint8_t decode[YKV_TTS_DECODE_BUFFER_BYTES];
    uint16_t gain_percent;
    pipeline_playback_t playback;
    volatile bool eof;
    volatile bool stop;
    volatile bool failed;
    volatile bool finished;
    esp_err_t finish_error;
    size_t samples;
    /* Feed-stall telemetry (never audio data): how long the decode task
     * waited for the feeder at prime/refill, and how long the feeder was
     * blocked on a full ring (back-pressure from slow playback). */
    int64_t prime_ms;
    int64_t feed_wait_ms;
    uint32_t feed_wait_count;
    int64_t feed_block_ms;
    uint32_t feed_block_count;
} pipeline_play_ctx_t;

static bool pipeline_hw_sink(const uint8_t *data, size_t length, void *opaque)
{
    pipeline_playback_t *playback = (pipeline_playback_t *)opaque;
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

static void pipeline_play_task(void *argument)
{
    pipeline_play_ctx_t *ctx = (pipeline_play_ctx_t *)argument;
    uint8_t raw[2048];
    /* Start playback as soon as a short initial cushion has arrived instead of
     * waiting for ~85% of the ring. The provider streams OpenAI raw PCM
     * (24 kHz mono, 48 kB/s) sentence by sentence; 8 KiB is ~170 ms and keeps
     * the time-to-first-sound low while the ring continues filling behind
     * playback and still absorbs later provider/Wi-Fi stalls. Short answers
     * smaller than the cushion start at EOF. */
    const int64_t prime_started = esp_timer_get_time();
    size_t prime = 8192U;
    if (prime > ctx->ring_capacity) prime = ctx->ring_capacity;
    while (!ctx->stop && !ctx->eof && !portal_audio_abort_check() &&
           pipeline_ring_available(&ctx->ring) < prime) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (portal_audio_abort_check()) ctx->stop = true;
    ctx->prime_ms = (esp_timer_get_time() - prime_started) / 1000;
    bool waiting = false;
    while (!ctx->stop) {
        if (portal_audio_abort_check()) {
            ctx->stop = true;
            break;
        }
        if (ctx->failed || ctx->playback.error != ESP_OK) break;
        /* End of stream: leave immediately once every byte has been consumed.
         * Waiting on an empty ring after the provider ended leaves the TX
         * completion queue idle long enough to fill with stale pointers; the
         * final flush write then overlaps an idle pointer eviction and is
         * miscounted as an active-write overrun (and it delays teardown by up
         * to 50 ms). */
        if (ctx->eof && pipeline_ring_available(&ctx->ring) == 0U) break;
        size_t got = pipeline_ring_receive(&ctx->ring, raw, sizeof(raw), 0U);
        if (got == 0U) {
            if (ctx->eof) break;
            const int64_t wait_started = esp_timer_get_time();
            /* Short slices so an eof raised by the feeder ends the wait
             * promptly instead of leaving the TX queue idle for 50 ms. */
            got = pipeline_ring_receive(&ctx->ring, raw, sizeof(raw), 5U);
            if (got == 0U) {
                if (!waiting) {
                    waiting = true;
                    ++ctx->feed_wait_count;
                }
                ctx->feed_wait_ms += (esp_timer_get_time() - wait_started) / 1000;
                continue;
            }
        }
        waiting = false;
        if (!ykv_wav_stream_feed(&ctx->stream, raw, got, pipeline_hw_sink,
                                 &ctx->playback)) {
            ctx->failed = true;
            break;
        }
    }
    if (!ctx->stop && !ctx->failed && ctx->playback.error == ESP_OK) {
        if (!ykv_wav_stream_finish(&ctx->stream, pipeline_hw_sink,
                                   &ctx->playback, &ctx->samples)) {
            ctx->failed = true;
        }
    }
    if (ctx->playback.started) {
        ctx->finish_error = audio_playback_finish();
    }
    ctx->finished = true;
    xSemaphoreGive(ctx->done);
    vTaskDelete(NULL);
}

/* Called after the provider answered 2xx and the WAV header was verified, just
 * before the first 44 header bytes are forwarded. Allocates the heap-aware
 * raw ring and starts the real-time decode/playback task. */
static esp_err_t pipeline_tts_start(void *opaque)
{
    pipeline_play_ctx_t *ctx = (pipeline_play_ctx_t *)opaque;
    /* The TTS answer is now playable (2xx + valid WAV header): fade the
     * thinking prompt out before the decode task enables the amplifier. */
    ykv_thinking_stop();
    if (portal_audio_abort_check()) return ESP_FAIL;
    if (ctx->gain_percent < YKV_TTS_PLAYBACK_GAIN_MIN_PERCENT ||
        ctx->gain_percent > YKV_TTS_PLAYBACK_GAIN_MAX_PERCENT) {
        ctx->gain_percent = YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT;
    }
    if (!ykv_wav_stream_init_unknown_gain(&ctx->stream, ctx->decode,
                                           sizeof(ctx->decode),
                                           ctx->gain_percent)) {
        return ESP_FAIL;
    }
    /* The playback ring is the provider/TLS stall cushion: at 48 kHz output a
     * 16 kHz 16-bit source streams at 32 kB/s (48 kB/s for the OpenAI 24 kHz
     * mono PCM stream), while the provider can pause for hundreds of ms or
     * during a Wi-Fi retransmit. Build the ring from independent blocks and
     * prefer PSRAM (16 KiB blocks, up to 2 MiB = ~43 s at 24 kHz mono); only
     * when PSRAM is unavailable fall back to the internal-RAM 4 KiB blocks. */
    ctx->ring_capacity = 0U;
    if (!pipeline_ring_init(&ctx->ring, PIPELINE_TTS_HEAP_RESERVE_BYTES)) {
        return ESP_ERR_NO_MEM;
    }
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    if (done == NULL) {
        pipeline_ring_deinit(&ctx->ring);
        return ESP_ERR_NO_MEM;
    }
    /* Publish the ring/handles before creating the priority-19 task: it
     * preempts this task immediately and reads ctx->ring/ring_capacity. */
    ctx->done = done;
    ctx->ring_capacity = ctx->ring.capacity;
    /* Real-time pacer: preempts the network task while decoded PCM is
     * ready, then blocks in the I2S write. It runs on the application core
     * at a priority above the network/lwIP tasks so TX DMA cannot be
     * starved by a Wi-Fi receive burst; it blocks in i2s_channel_write most
     * of the time and yields to lower-priority work whenever the ring is
     * empty. */
    if (xTaskCreatePinnedToCore(pipeline_play_task, "ykv_pipeplay",
                                PIPELINE_TTS_TASK_STACK, ctx,
                                PIPELINE_TTS_TASK_PRIO,
                                NULL, PIPELINE_TTS_TASK_CORE) != pdPASS) {
        ctx->done = NULL;
        ctx->ring_capacity = 0U;
        vSemaphoreDelete(done);
        pipeline_ring_deinit(&ctx->ring);
        return ESP_ERR_NO_MEM;
    }
    uart_bridge_logf("PIPE: tts-ring bytes=%u psram=%u free=%lu largest=%lu",
                     (unsigned)ctx->ring_capacity,
                     ctx->ring.in_psram ? 1U : 0U,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    return ESP_OK;
}

/* Upload-task side: push provider WAV bytes into the raw ring. Returns false
 * once the decode/playback side has failed or stopped so the HTTP stream
 * aborts promptly. */
static esp_err_t pipeline_stream_write(void *opaque, const uint8_t *data,
                                       size_t length)
{
    pipeline_play_ctx_t *ctx = (pipeline_play_ctx_t *)opaque;
    if (ctx->ring.block_count == 0U || ctx->ring.lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ctx->failed || ctx->playback.error != ESP_OK || ctx->stop ||
        portal_audio_abort_check()) {
        return ESP_FAIL;
    }
    size_t sent = 0U;
    while (sent < length) {
        if (ctx->failed || ctx->stop || portal_audio_abort_check()) return ESP_FAIL;
        const size_t ask = length - sent;
        const int64_t blocked_started = esp_timer_get_time();
        const size_t pushed = pipeline_ring_send(&ctx->ring, data + sent, ask,
                                                 50U);
        if (pushed < ask) {
            const int64_t blocked = (esp_timer_get_time() - blocked_started) / 1000;
            ctx->feed_block_ms += blocked;
            ++ctx->feed_block_count;
        }
        sent += pushed;
    }
    return ESP_OK;
}

/* Wait for the decode/playback task to drain the ring, finish the WAV and
 * release the audio session, then free the ring/task sync objects. */
static void pipeline_tts_finish(pipeline_play_ctx_t *ctx, esp_err_t *finish_error,
                                bool *failed, size_t *samples)
{
    *finish_error = ESP_OK;
    *failed = false;
    *samples = 0U;
    if (ctx->ring.block_count == 0U || ctx->ring.lock == NULL) {
        /* Start never created the task (allocation/task-create failure or a
         * provider failure before the WAV header); the caller maps `result`. */
        return;
    }
    ctx->eof = true;
    (void)xSemaphoreTake(ctx->done, portMAX_DELAY);
    *finish_error = ctx->finish_error;
    *failed = ctx->failed;
    *samples = ctx->samples;
    uart_bridge_logf("PIPE: play-feed ring=%u prime_ms=%ld feed_wait_ms=%ld "
                     "feed_wait_n=%lu feed_block_ms=%ld feed_block_n=%lu",
                     (unsigned)ctx->ring_capacity, (long)ctx->prime_ms,
                     (long)ctx->feed_wait_ms,
                     (unsigned long)ctx->feed_wait_count,
                     (long)ctx->feed_block_ms,
                     (unsigned long)ctx->feed_block_count);
    /* The task sets finished before giving done and never touches ctx after
     * that, so the ring/semaphore can be released now. */
    pipeline_ring_deinit(&ctx->ring);
    vSemaphoreDelete(ctx->done);
    ctx->ring_capacity = 0U;
    ctx->done = NULL;
}

static void pipeline_fail(pipeline_state_t stage, const char *error, int status)
{
    if (ykv_thinking_active()) ykv_thinking_stop();
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_pipeline.state = PIPELINE_FAILED;
    s_pipeline.failed_at = stage;
    s_pipeline.error = error;
    s_pipeline.error_status = status;
    s_pipeline.llm_status = stage == PIPELINE_LLM ? status : s_pipeline.llm_status;
    s_pipeline.tts_status = stage == PIPELINE_TTS ? status : s_pipeline.tts_status;
    (void)xSemaphoreGive(s_record_lock);
    if (!s_turn_abort) status_led_report_error();
    uart_bridge_logf("PIPE: failed stage=%s error=%s status=%d",
                     pipeline_state_name(stage), error, status);
}

/* Sanitized stage telemetry: only heap/stack counters and stage names are
 * logged, never transcript, answer, URL or header values. */
static void pipeline_log_heap(const char *stage)
{
    uart_bridge_logf("PIPE: heap %s free=%lu largest=%lu min=%lu stack=%u",
                     stage,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

typedef struct {
    ykv_tts_stream_request_t *tts;
    bool failed;
    bool logged;
} pipeline_early_bridge_t;

/* First LLM content delta opens the TTS stream:true SSE request body (chunked)
 * and appends escaped answer text; the TTS response is read after the LLM SSE
 * ends and its final JSON tail is written. A TTS body write failure does not
 * abort the LLM stream: the answer is still published and the TTS stage maps
 * the failure exactly as a non-early TTS request. */
static bool pipeline_early_llm_delta(const char *text, size_t length,
                                     void *opaque)
{
    pipeline_early_bridge_t *bridge = (pipeline_early_bridge_t *)opaque;
    if (bridge == NULL || length == 0U) return true;
    if (!bridge->logged) {
        bridge->logged = true;
        uart_bridge_logf("PIPE: early tts first delta tts=%u",
                         bridge->tts != NULL ? 1U : 0U);
    }
    if (bridge->tts != NULL && !bridge->failed) {
        if (ykv_tts_stream_text(bridge->tts, text, length) != ESP_OK) {
            bridge->failed = true;
        }
    }
    return true;
}

/* Called on the STT upload task after it has released its own buffers, so the
 * LLM config and streaming request buffer are allocated only when the previous
 * chain and the STT capture are done. The transcript is published in
 * s_record.text and passed unchanged; the answer buffer becomes owned by
 * s_pipeline.answer on success (no second full-length copy). */
static void pipeline_run(char *transcript)
{
    const bool allow = current_legacy_insecure_http();
    pipeline_log_heap("stage-begin");
    ykv_llm_test_config_t *config = s_early_llm_config;
    s_early_llm_config = NULL;
    const bool config_loaded = config != NULL;
    if (config == NULL) {
        config = (ykv_llm_test_config_t *)malloc(sizeof(*config));
    }
    if (config == NULL) {
        if (s_early_llm != NULL) {
            ykv_llm_stream_free(s_early_llm);
            s_early_llm = NULL;
        }
        stt_early_raw_release();
        uart_bridge_logf("PIPE: alloc failed part=config free=%lu largest=%lu",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        pipeline_fail(PIPELINE_LLM, "memory", 0);
        return;
    }
    /* LLM stage. A failed LLM stage wins over audio even if a playback attempt
     * is needed to release the audio lock. The transcript is passed through
     * unchanged (it is already single-line JSON-safe from the STT parser); the
     * saved system_prompt (if any) is sent as the leading system message. */
    pipeline_state_t failed_stage = PIPELINE_IDLE;
    const char *error = NULL;
    int error_status = 0;
    int llm_status = 0;
    int tts_status = 0;
    size_t tts_consumed = 0U;
    size_t tts_samples = 0U;
    const size_t answer_size = YKV_HTTP_RESPONSE_MAX + 1U;
    char *answer = NULL;
    bool llm_ready = false;
    if (transcript[0] == '\0') {
        error = "empty_transcript";
        failed_stage = PIPELINE_LLM;
    } else {
        if (!config_loaded) ykv_llm_test_defaults(config);
        if ((!config_loaded &&
             ykv_llm_test_store_load(config, NULL) != YKV_LLM_TEST_STORE_OK) ||
            !ykv_llm_test_config_valid(config, allow)) {
            error = "not_configured";
            failed_stage = PIPELINE_LLM;
        } else {
            llm_ready = true;
        }
    }
    /* Early LLM body was built from raw SSE deltas. Only reuse it when the
     * final hygienic transcript is byte-identical (it is what the request
     * body already contains); otherwise close it and use one normal request
     * with the published transcript. */
    const bool early_llm_mismatch =
        s_early_llm != NULL &&
        (s_early_llm_write_failed || s_early_llm_raw == NULL ||
         strcmp(s_early_llm_raw, transcript) != 0);
    if (early_llm_mismatch || (s_early_llm != NULL &&
                               (!llm_ready || failed_stage != PIPELINE_IDLE))) {
        ykv_llm_stream_free(s_early_llm);
        s_early_llm = NULL;
        s_early_llm_write_failed = false;
    }
    const bool early_llm_reused = s_early_llm != NULL;
    if (s_early_llm_attempted) {
        uart_bridge_logf("PIPE: early llm reused=%u mismatch=%u log=%u",
                         early_llm_reused ? 1U : 0U,
                         early_llm_mismatch ? 1U : 0U,
                         s_early_llm_logged ? 1U : 0U);
    }
    stt_early_raw_release();
    if (failed_stage == PIPELINE_IDLE && llm_ready) {
        /* Allocate the answer only after the stored config (with its optional
         * long prompt) has been parsed, so NVS blob + cJSON tree parsing and
         * the 16 KiB answer buffer never share one heap peak. */
        answer = (char *)memory_plan_alloc(answer_size,
                                         MEMORY_PLAN_PSRAM_PREFERRED);
        if (answer == NULL) {
            error = "memory";
            failed_stage = PIPELINE_LLM;
            uart_bridge_logf("PIPE: alloc failed part=answer free=%lu largest=%lu",
                             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        }
    }
    if (failed_stage == PIPELINE_IDLE) {
        pipeline_log_heap("config-loaded");
        /* Load TTS settings before the LLM stream so the first LLM delta can
         * open the TTS stream request immediately. A missing TTS configuration
         * is still reported at the TTS stage (after a successful LLM),
         * preserving error precedence. */
        const char *tts_pre_error = NULL;
        ykv_tts_stream_request_t *tts_stream = NULL;
        pipeline_play_ctx_t decode;
        memset(&decode, 0, sizeof(decode));
        ykv_llm_test_config_t *tts_cfg =
            (ykv_llm_test_config_t *)malloc(sizeof(*tts_cfg));
        if (tts_cfg == NULL) {
            tts_pre_error = "memory";
        } else {
            ykv_llm_test_defaults(tts_cfg);
            if (ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, tts_cfg,
                                            NULL) != YKV_LLM_TEST_STORE_OK ||
                !ykv_tts_test_config_valid(tts_cfg, allow)) {
                tts_pre_error = "not_configured";
            } else if (!audio_is_ready()) {
                tts_pre_error = "audio_unavailable";
            } else {
                decode.gain_percent = tts_cfg->playback_gain_percent;
                tts_stream = ykv_tts_stream_begin(
                    tts_cfg, &tts_status, pipeline_tts_start,
                    pipeline_stream_write, &decode);
                if (tts_stream == NULL) tts_pre_error = "memory";
            }
            ykv_llm_test_wipe(tts_cfg);
            free(tts_cfg);
        }
        pipeline_early_bridge_t bridge;
        memset(&bridge, 0, sizeof(bridge));
        bridge.tts = tts_stream;
        esp_err_t result = ESP_OK;
        if (s_early_llm != NULL && !s_early_llm_write_failed) {
            result = ykv_llm_stream_run(s_early_llm, answer, answer_size,
                                        pipeline_early_llm_delta, &bridge);
            llm_status = s_early_llm_status;
            ykv_llm_stream_free(s_early_llm);
            s_early_llm = NULL;
        } else {
            if (s_early_llm != NULL) {
                ykv_llm_stream_free(s_early_llm);
                s_early_llm = NULL;
            }
            result = ykv_llm_test_chat(config, allow, transcript, answer,
                                       answer_size, &llm_status);
        }
        if (result != ESP_OK) {
            error = result == ESP_ERR_NO_MEM ? "memory"
                : llm_status != 0 && (llm_status < 200 || llm_status >= 300)
                    ? "upstream_status"
                : llm_status >= 200 && llm_status < 300 ? "invalid_response"
                : "request_failed";
            error_status = llm_status;
            failed_stage = PIPELINE_LLM;
        }
        /* Release the LLM config (including a long system prompt) before the
         * TTS stage/playback ring allocation. */
        ykv_llm_test_wipe(config);
        free(config);
        config = NULL;
        if (failed_stage != PIPELINE_IDLE) {
            if (tts_stream != NULL) ykv_tts_stream_free(tts_stream);
        } else {
            answer = text_shrink(answer);
            pipeline_log_heap("llm-done");
            (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
            text_attach(&s_pipeline.answer, answer);
            answer = NULL;
            s_pipeline.llm_status = llm_status;
            s_pipeline.state = PIPELINE_TTS;
            const char *speech_text = s_pipeline.answer;
            const size_t speech_length =
                speech_text != NULL ? strlen(speech_text) : 0U;
            (void)xSemaphoreGive(s_record_lock);
            uart_bridge_logf("PIPE: llm done status=%d chars=%u early=%u",
                             llm_status, (unsigned)speech_length,
                             bridge.logged ? 1U : 0U);
            if (speech_length == 0U || *speech_text == ' ' ||
                *speech_text == '\t' || *speech_text == '\r' ||
                *speech_text == '\n') {
                error = "no_audio";
                failed_stage = PIPELINE_TTS;
            } else if (tts_pre_error != NULL) {
                error = tts_pre_error;
                failed_stage = PIPELINE_TTS;
            } else if (tts_stream == NULL) {
                error = "not_configured";
                failed_stage = PIPELINE_TTS;
            } else {
                pipeline_log_heap("tts-config-loaded");
                wake_set_enabled(false);
                /* If the LLM provider answered as non-SSE JSON (no content
                 * deltas reached the callback), the early TTS body has no text
                 * yet; append the complete answer before sending the tail. */
                if (!bridge.logged &&
                    ykv_tts_stream_text(tts_stream, speech_text,
                                        speech_length) != ESP_OK) {
                    bridge.failed = true;
                }
                result = ykv_tts_stream_run(tts_stream);
                pipeline_log_heap("tts-done");
                esp_err_t finish_error = ESP_OK;
                bool decode_failed = false;
                size_t decode_samples = 0U;
                pipeline_tts_finish(&decode, &finish_error, &decode_failed,
                                    &decode_samples);
                tts_consumed = decode.stream.consumed;
                tts_samples = decode.samples;
                /* Audio errors require a real sink/start or finish. A provider/
                 * decoder failure before PCM is not mislabelled as hardware. */
                if (finish_error != ESP_OK ||
                    (decode_failed && decode.playback.started)) {
                    error = "audio_failed";
                    error_status = 0;
                    failed_stage = PIPELINE_TTS;
                } else if (decode_failed) {
                    error = tts_status >= 200 && tts_status < 300
                        ? "invalid_response" : "request_failed";
                    error_status = tts_status;
                    failed_stage = PIPELINE_TTS;
                } else if (result == ESP_OK && !decode.playback.started) {
                    error = "no_audio";
                    error_status = tts_status;
                    failed_stage = PIPELINE_TTS;
                } else if (result != ESP_OK) {
                    error = result == ESP_ERR_NO_MEM ? "memory"
                        : tts_status != 0 && (tts_status < 200 || tts_status >= 300)
                            ? "upstream_status"
                        : tts_status >= 200 && tts_status < 300 ? "invalid_response"
                        : "request_failed";
                    error_status = tts_status;
                    failed_stage = PIPELINE_TTS;
                }
                uart_bridge_logf("PIPE: tts bytes=%lu samples=%lu failed=%u error=%s",
                                 (unsigned long)tts_consumed,
                                 (unsigned long)decode_samples,
                                 decode_failed ? 1U : 0U,
                                 error != NULL ? error : "none");
            }
            if (tts_stream != NULL) ykv_tts_stream_free(tts_stream);
        }
    } else {
        if (s_early_llm != NULL) {
            ykv_llm_stream_free(s_early_llm);
            s_early_llm = NULL;
        }
        stt_early_raw_release();
    }
    if (config != NULL) {
        ykv_llm_test_wipe(config);
        free(config);
    }
    stt_early_raw_release();
    if (failed_stage != PIPELINE_IDLE) {
        if (answer != NULL) {
            memset(answer, 0, answer_size);
            heap_caps_free(answer);
        }
        pipeline_fail(failed_stage, error, error_status);
        return;
    }
    (void)xSemaphoreTake(s_record_lock, portMAX_DELAY);
    s_pipeline.tts_status = tts_status;
    s_pipeline.bytes = (unsigned)tts_consumed;
    s_pipeline.samples = (unsigned)tts_samples;
    s_pipeline.state = PIPELINE_DONE;
    s_pipeline.error = NULL;
    portal_note_successful_playback();
    (void)xSemaphoreGive(s_record_lock);
    status_led_clear_error_events();
    uart_bridge_logf("PIPE: done llm=%d tts=%d bytes=%lu samples=%lu",
                     llm_status, tts_status,
                     (unsigned long)tts_consumed, (unsigned long)tts_samples);
}

/* WebUI direct-to-HAT streaming test: send {"input":"..."} to the saved TTS
 * endpoint with OpenAI stream:true (raw PCM), decode in the same real-time
 * ring/player used by the device STT->LLM->TTS pipeline, and return JSON after
 * the Voice HAT playback has finished. */
static esp_err_t tts_test_play_request_post_impl(httpd_req_t *request)
{
    char *body = NULL;
    size_t used = 0U;
    if (!read_json_body_max(request, YKV_LLM_TEST_REQUEST_BODY_MAX, &body, &used)) return ESP_OK;
    const size_t prompt_size = used + 1U;
    char *prompt = (char *)memory_plan_alloc(prompt_size,
                                               MEMORY_PLAN_PSRAM_PREFERRED);
    if (prompt == NULL) {
        memset(body, 0, used);
        free(body);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    const bool parsed_prompt = ykv_tts_test_parse_prompt(body, used, prompt,
                                                         prompt_size);
    memset(body, 0, used);
    free(body);
    if (!parsed_prompt) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return request_error(request, "400 Bad Request", "invalid_input", "input");
    }
    if (!wifi_mgmt_sta_connected()) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "409 Conflict", "{\"error\":\"sta_down\"}");
    }
    if (!audio_is_ready()) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"audio_unavailable\"}");
    }
    ykv_llm_test_config_t *config =
        (ykv_llm_test_config_t *)malloc(sizeof(*config));
    if (config == NULL) {
        memset(prompt, 0, prompt_size);
        heap_caps_free(prompt);
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    ykv_llm_test_defaults(config);
    const ykv_llm_test_store_status_t loaded =
        ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, config, NULL);
    const bool allow = current_legacy_insecure_http();
    if (loaded != YKV_LLM_TEST_STORE_OK ||
        !ykv_tts_test_config_valid(config, allow)) {
        memset(prompt, 0, prompt_size);
        ykv_llm_test_wipe(config);
        heap_caps_free(prompt);
        free(config);
        return send_json(request, "409 Conflict", "{\"error\":\"not_configured\"}");
    }
    wake_set_enabled(false);
    pipeline_play_ctx_t decode;
    memset(&decode, 0, sizeof(decode));
    decode.gain_percent = config->playback_gain_percent;
    int tts_status = 0;
    const esp_err_t result = ykv_tts_test_stream(
        config, allow, prompt, &tts_status, pipeline_tts_start,
        pipeline_stream_write, &decode);
    memset(prompt, 0, prompt_size);
    heap_caps_free(prompt);
    ykv_llm_test_wipe(config);
    free(config);
    esp_err_t finish_error = ESP_OK;
    bool decode_failed = false;
    size_t decode_samples = 0U;
    pipeline_tts_finish(&decode, &finish_error, &decode_failed, &decode_samples);
    const size_t consumed = decode.stream.consumed;
    if (finish_error != ESP_OK ||
        (decode_failed && decode.playback.started)) {
        return send_json(request, "500 Internal Server Error",
                         "{\"error\":\"audio_failed\"}");
    }
    if (decode_failed) {
        return tts_status >= 200 && tts_status < 300
            ? send_json(request, "502 Bad Gateway",
                        "{\"ok\":false,\"error\":\"invalid_response\"}")
            : send_upstream_error(request, tts_status);
    }
    if (result == ESP_OK && !decode.playback.started) {
        return send_json(request, "502 Bad Gateway",
                         "{\"ok\":false,\"error\":\"invalid_response\"}");
    }
    if (result != ESP_OK) {
        return result == ESP_ERR_NO_MEM
            ? send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}")
            : send_upstream_error(request, tts_status);
    }
    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"bytes\":%lu,\"samples\":%lu}",
                   (unsigned long)consumed, (unsigned long)decode_samples);
    return send_json(request, "200 OK", response);
}

static esp_err_t tts_test_play_request_post(httpd_req_t *request)
{
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    const esp_err_t result = tts_test_play_request_post_impl(request);
    portal_exclusive_release();
    return result;
}

static esp_err_t tts_test_play_post(httpd_req_t *request)
{
    if (!audio_is_ready()) {
        return send_json(request, "503 Service Unavailable", "{\"error\":\"audio_unavailable\"}");
    }
    if (portal_pipeline_busy()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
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
    /* Manual playback owns audio and excludes turns, WakeNet and concurrent
     * portal backup/restore for the whole transfer/playback. */
    if (!portal_exclusive_begin()) {
        return send_json(request, "409 Conflict", "{\"error\":\"busy\"}");
    }
    uint8_t *rx = (uint8_t *)malloc(TTS_PLAY_RX_CHUNK);
    tts_play_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.decode = (uint8_t *)malloc(YKV_TTS_DECODE_BUFFER_BYTES);
    ctx.total = (uint32_t)request->content_len;
    ctx.gain_percent = YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT;
    ykv_llm_test_config_t *gain_cfg =
        (ykv_llm_test_config_t *)malloc(sizeof(*gain_cfg));
    if (gain_cfg != NULL) {
        ykv_llm_test_defaults(gain_cfg);
        if (ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, gain_cfg,
                                        NULL) == YKV_LLM_TEST_STORE_OK &&
            ykv_tts_test_config_valid(gain_cfg, true)) {
            ctx.gain_percent = gain_cfg->playback_gain_percent;
        }
        ykv_llm_test_wipe(gain_cfg);
        free(gain_cfg);
    }
    ctx.playback.error = ESP_OK;
    ctx.stream_ok = true;
    const size_t internal_largest = heap_caps_get_largest_free_block(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t spiram_free = heap_caps_get_free_size(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* The playback ring is a CPU-only jitter buffer (the decode task copies
     * into its internal stack before I2S writes), so it belongs in PSRAM.
     * xStreamBufferCreate() routes through FreeRTOS pvPortMalloc(), which on
     * ESP-IDF only serves internal RAM: after Wi-Fi/TLS/STT the largest
     * internal block can fall below the ring size and the endpoint returned
     * 503 "memory" while megabytes of PSRAM were free. Allocate the storage
     * explicitly from PSRAM first, then internal RAM, and build a static
     * stream buffer around it (xStreamBufferCreateStatic never heap-allocates
     * its storage or control block). */
    static const size_t ring_sizes[] = {
        TTS_PLAY_PREFERRED_RING_BYTES, 1024U * 1024U, 512U * 1024U,
        262144U, 131072U, 98304U, 65536U, 49152U, 32768U
    };
    ctx.ring_capacity = 0U;
    ctx.ring = NULL;
    ctx.ring_storage = NULL;
    ctx.ring_in_psram = false;
    for (size_t i = 0U; i < sizeof(ring_sizes) / sizeof(ring_sizes[0]) &&
                       ctx.ring == NULL; ++i) {
        const size_t size = ring_sizes[i];
        if (size > TTS_PLAY_PREFERRED_RING_BYTES) continue;
        uint8_t *storage = (uint8_t *)memory_plan_alloc(
            size, MEMORY_PLAN_PSRAM_ONLY);
        bool in_psram = storage != NULL;
        if (storage == NULL) {
            storage = (uint8_t *)memory_plan_alloc(
                size, MEMORY_PLAN_INTERNAL_ONLY);
        }
        if (storage == NULL) {
            /* PSRAM may be temporarily exhausted by another owner; last
             * resort is the dynamic internal allocation. */
            ctx.ring = xStreamBufferCreate(size, 1U);
            if (ctx.ring != NULL) {
                ctx.ring_capacity = size;
                break;
            }
            continue;
        }
        ctx.ring = xStreamBufferCreateStatic(size, 1U, storage,
                                             &ctx.ring_static);
        if (ctx.ring != NULL) {
            ctx.ring_storage = storage;
            ctx.ring_in_psram = in_psram;
            ctx.ring_capacity = size;
            break;
        }
        free(storage);
    }
    ctx.done = xSemaphoreCreateBinary();
    const bool stream_inited = ctx.decode != NULL &&
        ykv_wav_stream_init_gain(&ctx.stream, ctx.total, ctx.decode,
                                 YKV_TTS_DECODE_BUFFER_BYTES,
                                 ctx.gain_percent);
    if (rx == NULL || ctx.decode == NULL || ctx.ring == NULL || ctx.done == NULL ||
        !stream_inited) {
        uart_bridge_logf("TTS-PLAY-ALLOC: rx=%u decode=%u ring=%u cap=%u done=%u stream=%u "
                         "internal_free=%u internal_largest=%u psram_free=%u total=%u",
                         rx != NULL ? 1U : 0U, ctx.decode != NULL ? 1U : 0U,
                         ctx.ring != NULL ? 1U : 0U, (unsigned)ctx.ring_capacity,
                         ctx.done != NULL ? 1U : 0U, stream_inited ? 1U : 0U,
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                         (unsigned)internal_largest, (unsigned)spiram_free,
                         (unsigned)ctx.total);
        free(rx); free(ctx.decode);
        if (ctx.ring != NULL) vStreamBufferDelete(ctx.ring);
        free(ctx.ring_storage);
        if (ctx.done != NULL) vSemaphoreDelete(ctx.done);
        portal_exclusive_release();
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    uart_bridge_logf("TTS-PLAY-ALLOC: ring=%u psram=%u internal_free=%u internal_largest=%u "
                     "psram_free=%u total=%u",
                     (unsigned)ctx.ring_capacity, ctx.ring_in_psram ? 1U : 0U,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)internal_largest, (unsigned)spiram_free,
                     (unsigned)ctx.total);
    /* Real-time pacer: preempts the HTTP worker while PCM is ready, then blocks
     * in the I2S write. Runs on the application core above network priorities
     * so Wi-Fi/lwIP bursts cannot starve the I2S TX queue. */
    if (xTaskCreatePinnedToCore(tts_play_decode_task, "ykv_ttsdec",
                                TTS_PLAY_TASK_STACK, &ctx,
                                PIPELINE_TTS_TASK_PRIO,
                                NULL, PIPELINE_TTS_TASK_CORE) != pdPASS) {
        uart_bridge_logf("TTS-PLAY-ALLOC: task create failed stack=%u internal_free=%u "
                         "internal_largest=%u largest_free=%u",
                         (unsigned)TTS_PLAY_TASK_STACK,
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
        free(rx); free(ctx.decode);
        vStreamBufferDelete(ctx.ring);
        free(ctx.ring_storage);
        vSemaphoreDelete(ctx.done);
        portal_exclusive_release();
        return send_json(request, "503 Service Unavailable", "{\"error\":\"memory\"}");
    }
    wake_set_enabled(false);
    const size_t total = (size_t)request->content_len;
    size_t received = 0U;
    bool receive_failed = false;
    bool decode_failed = false;
    unsigned timeouts = 0U;
    while (received < total) {
        size_t want = total - received;
        if (want > TTS_PLAY_RX_CHUNK) want = TTS_PLAY_RX_CHUNK;
        const int got = httpd_req_recv(request, (char *)rx, want);
        if (got == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 3U) { receive_failed = true; break; }
            continue;
        }
        if (got <= 0) { receive_failed = true; break; }
        timeouts = 0U;
        received += (size_t)got;
        if (s_turn_abort) { decode_failed = true; break; }
        if (decode_failed) continue; /* drain the body so the 400 is delivered */
        if (ctx.failed) { decode_failed = true; continue; }
        size_t sent = 0U;
        while (sent < (size_t)got) {
            if (ctx.failed) { decode_failed = true; break; }
            sent += xStreamBufferSend(ctx.ring, rx + sent, (size_t)got - sent,
                                      pdMS_TO_TICKS(100));
        }
    }
    if (received != total || receive_failed || decode_failed) ctx.stop = true;
    (void)xSemaphoreTake(ctx.done, portMAX_DELAY);
    if (!ctx.stream_ok) decode_failed = true;
    const esp_err_t finish_error = ctx.finish_error;
    uart_bridge_logf("TTS-PLAY-HTTP: received=%u/%u recv_fail=%u decode_fail=%u "
                     "play_err=%d finish_err=%d",
                     (unsigned)received, (unsigned)total,
                     receive_failed ? 1U : 0U, decode_failed ? 1U : 0U,
                     (int)ctx.playback.error, (int)finish_error);
    vStreamBufferDelete(ctx.ring);
    free(ctx.ring_storage);
    vSemaphoreDelete(ctx.done);
    free(rx);
    free(ctx.decode);
    portal_exclusive_release();
    if (ctx.playback.error != ESP_OK) {
        return send_json(request, "500 Internal Server Error", "{\"error\":\"audio_failed\"}");
    }
    if (received != total || receive_failed) {
        return send_json(request, "400 Bad Request", "{\"error\":\"transfer_failed\"}");
    }
    if (decode_failed) {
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
    s_allow_insecure = s_config->network.allow_insecure_http;
    s_callbacks = *callbacks;
    s_generation = initial_generation;
    stt_test_ready_refresh(s_allow_insecure);
    /* AirPlay (RAOP) receiver: RTSP on TCP 5000 plus UDP audio/control/timing.
     * An ANNOUNCE preempts an active voice turn through the prepare callback. */
    if (s_config->network.device_name[0] != '\0') {
        airplay_set_device_name(s_config->network.device_name);
    }
    ykv_http_set_abort_check(portal_audio_abort_check);
    airplay_set_callbacks(&kAirplayCallbacks, NULL);
    airplay_start();
    httpd_config_t configuration = HTTPD_DEFAULT_CONFIG();
    configuration.max_uri_handlers = 40U;
    /* Extra sockets serve the log panel, AirPlay and the outbound
     * STT/LLM/TTS clients with CONFIG_LWIP_MAX_SOCKETS=16. */
    configuration.max_open_sockets = 6U;
    /* The LLM/TTS test-panel proxies perform HTTPS from the HTTP worker task. */
    configuration.stack_size = 12288U;
    /* Required for the wildcard captive-probe fallback route to match; the
     * default matcher is exact-string only and returns 404 for probe paths. */
    configuration.uri_match_fn = httpd_uri_match_wildcard;
    configuration.lru_purge_enable = true;
    configuration.recv_wait_timeout = 15;
    /* Long streamed TTS responses cross a weak Wi-Fi link; allow a slow
     * browser to drain for 30 s before the response socket is dropped. */
    configuration.send_wait_timeout = 30;
    if (httpd_start(&s_server, &configuration) != ESP_OK) goto fail;
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root_get},
        {.uri = "/api/logs", .method = HTTP_GET, .handler = logs_get},
        {.uri = "/api/logs/stream", .method = HTTP_GET, .handler = logs_stream_get},
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_get},
        {.uri = "/api/config", .method = HTTP_GET, .handler = config_get},
        {.uri = "/api/config", .method = HTTP_POST, .handler = config_post},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post},
        {.uri = "/api/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_get},
        {.uri = "/api/diagnostics", .method = HTTP_GET, .handler = diagnostics_get},
        {.uri = "/api/backup", .method = HTTP_GET, .handler = backup_get},
        {.uri = "/api/backup/restore", .method = HTTP_POST, .handler = backup_restore_post},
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
        {.uri = "/api/tts-test/play-request", .method = HTTP_POST,
         .handler = tts_test_play_request_post},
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
        {.uri = "/api/ota/status", .method = HTTP_GET, .handler = ota_status_get},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = ota_post},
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

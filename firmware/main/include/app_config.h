#ifndef YANKIVO_APP_CONFIG_H
#define YANKIVO_APP_CONFIG_H

/* Phase 1 trusted-LAN configuration. HTTP and NVS are deliberately unencrypted
 * by the product owner; this does not authorize logging or HTTP readback of
 * secrets. No provider URL, credential or password is compiled into the image.
 * Logical headers_line input is exactly "Authorization: <complete value>".
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_CONFIG_SCHEMA_VERSION 4U
#define APP_CONFIG_BASE_URL_MAX 192U
#define APP_CONFIG_MODEL_ID_MAX 64U
#define APP_CONFIG_VOICE_ID_MAX 64U
#define APP_CONFIG_LANGUAGE_MAX 8U
#define APP_CONFIG_AUTH_VALUE_MAX 384U
#define APP_CONFIG_AUTH_HEADER_MAX (APP_CONFIG_AUTH_VALUE_MAX + 15U)
#define APP_CONFIG_SSID_MAX 32U
#define APP_CONFIG_WIFI_PASS_MAX 64U
#define APP_CONFIG_DEVICE_NAME_MAX 32U
/* STT capture/upload size is no longer a stored setting: each session derives
 * it live from 25% of free heap, capped at 30 s (stt_budget.h). The legacy struct field and
 * JSON key stay read-compatible for existing NVS records and backups. */
#define APP_CONFIG_MISSING_MAX 192U
#define APP_CONFIG_POST_MAX 7680U
/* Local Voice HAT TTS playback gain, stored in the ttstest record as a
 * percentage of the decoded PCM amplitude. It is applied after decoding and
 * resampling to the 48 kHz stereo 32-bit I2S frame and saturates to the signed
 * 16-bit range (so values above 100 can clip loud peaks). */
#define YKV_TTS_PLAYBACK_GAIN_MIN_PERCENT 50U
#define YKV_TTS_PLAYBACK_GAIN_MAX_PERCENT 400U
#define YKV_TTS_PLAYBACK_GAIN_DEFAULT_PERCENT 100U

typedef struct {
    char base_url[APP_CONFIG_BASE_URL_MAX + 1U];
    char model_id[APP_CONFIG_MODEL_ID_MAX + 1U];
    /* Only the value after "Authorization: " is retained. The outbound client
     * supplies the literal header name itself, not user-controlled header data. */
    char authorization_value[APP_CONFIG_AUTH_VALUE_MAX + 1U];
    uint16_t timeout_s;
} ykv_service_config_t;

typedef struct {
    char ssid[APP_CONFIG_SSID_MAX + 1U];
    char password[APP_CONFIG_WIFI_PASS_MAX + 1U];
    char device_name[APP_CONFIG_DEVICE_NAME_MAX + 1U];
    /* Retained for schema-4/NVS compatibility with existing records. Provider
     * base URLs accept http:// and https:// regardless of this legacy flag;
     * the portal no longer edits it and validation ignores it. */
    bool allow_insecure_http;
} ykv_network_config_t;

typedef struct {
    uint32_t version;
    bool complete;
    ykv_network_config_t network;
    ykv_service_config_t stt;
    char language[APP_CONFIG_LANGUAGE_MAX + 1U];
    /* Deprecated: kept only to preserve the NVS record layout and to accept
     * old backups/POSTs; ignored everywhere. */
    uint32_t stt_max_upload_bytes;
    ykv_service_config_t llm;
    ykv_service_config_t tts;
    char voice_id[APP_CONFIG_VOICE_ID_MAX + 1U];
    uint16_t tts_speed_x100;
} ykv_app_config_t;

typedef enum {
    YKV_CONFIG_INPUT_OK = 0,
    YKV_CONFIG_INPUT_JSON,
    YKV_CONFIG_INPUT_OBJECT,
    YKV_CONFIG_INPUT_UNKNOWN_FIELD,
    YKV_CONFIG_INPUT_TYPE,
    YKV_CONFIG_INPUT_LENGTH,
    YKV_CONFIG_INPUT_URL,
    YKV_CONFIG_INPUT_AUTH,
    YKV_CONFIG_INPUT_NUMBER,
    YKV_CONFIG_INPUT_TOO_LARGE,
    YKV_CONFIG_INPUT_INCOMPLETE,
    YKV_CONFIG_INPUT_MEMORY
} ykv_config_input_status_t;

typedef struct {
    ykv_config_input_status_t status;
    const char *field; /* Static logical field name; never submitted data. */
} ykv_config_input_error_t;

void ykv_app_config_defaults(ykv_app_config_t *config);

/* Absolute HTTP or HTTPS base URL whose path is exactly /v1. Host is ASCII DNS
 * or dotted IPv4, optionally followed by a port. No query, fragment, userinfo,
 * credentials, other scheme, implicit /v1 or arbitrary endpoint path is accepted.
 * allow_insecure_http is a legacy compatibility parameter and is ignored.
 */
bool ykv_config_valid_base_url(const char *base_url, bool allow_insecure_http);

/* Encodes the full plaintext backup document (Wi-Fi password and service
 * Authorization values included). This is intentionally the only secret
 * serializer and is used only by the explicit local backup/download endpoint.
 * If include_services is false only the Wifi/device group is emitted (first
 * setup stage has no service records to disclose). Returns JSON size incl. NUL
 * or 0 on invalid input/overflow. */
size_t ykv_app_config_backup_json_size(const ykv_app_config_t *config,
                                       bool include_services);
bool ykv_app_config_backup_json(const ykv_app_config_t *config,
                                bool include_services,
                                char *output, size_t output_size);

/* Parse exactly a complete Authorization header line, without CR/LF:
 *     Authorization: Bearer local-development-token
 * The returned secret is the value only. Empty input is handled by the caller
 * as retain-secret and is not valid for this function itself.
 */
bool ykv_config_parse_authorization_header(const char *header,
                                           char *authorization_value,
                                           size_t value_size);

/* Merge and validate an entire portal POST. Missing or empty Authorization
 * inputs retain old secrets; initial missing secrets still fail closed. Missing
 * or empty Wi-Fi passwords retain; null selects an open network. On every error
 * candidate is restored to current and no partial configuration is publishable.
 */
ykv_config_input_status_t ykv_app_config_apply_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error);

/* Restore of a full backup document. Uses the same strict schema-4 validation
 * as POST /api/config but does not require completeness (a Wi-Fi-only backup is
 * valid); it still rejects malformed/unknown/invalid fields. Missing fields
 * take defaults rather than retaining the current device's secrets. */
ykv_config_input_status_t ykv_app_config_apply_backup_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error);

/* First-setup Wi-Fi stage: accepts only a strict "wifi" object, requires a
 * non-empty SSID, retains an empty password and clears it only for JSON null.
 * The resulting candidate is a valid provisioning-stage config even when the
 * service groups are still missing; runtime conversation paths stay gated by
 * ykv_app_config_complete(). On error candidate is restored to current. */
ykv_config_input_status_t ykv_app_config_apply_wifi_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error);

bool ykv_app_config_wifi_ready(const ykv_app_config_t *config);

bool ykv_app_config_complete(const ykv_app_config_t *config,
                             char *missing, size_t missing_size);

/* Public, secret-free GET. There is no masked Authorization or password value;
 * only password_configured / headers_configured booleans expose presence.
 */
bool ykv_app_config_public_json(const ykv_app_config_t *config,
                                char *output, size_t output_size);

/* Only these three fixed downstream routes are allowed. allow_insecure_http is
 * a legacy compatibility parameter and is ignored; both http:// and https://
 * service base URLs are accepted. */
bool ykv_app_config_endpoint(const ykv_service_config_t *service, bool allow_insecure_http,
                             const char *suffix, char *output, size_t output_size);

const char *ykv_config_input_status_name(ykv_config_input_status_t status);

#ifdef __cplusplus
}
#endif
#endif

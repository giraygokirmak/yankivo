#ifndef YANKIVO_LLM_TEST_CONFIG_H
#define YANKIVO_LLM_TEST_CONFIG_H

/* Device-persisted LLM test-panel endpoint. The record is stored as JSON in
 * plaintext NVS (explicitly accepted for the trusted LAN); GET exposes header
 * names only and never returns a header value. */

#include "app_config.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YKV_LLM_TEST_SCHEMA_VERSION 1U
#define YKV_LLM_TEST_STORE_KEY "llmtest"
#define YKV_TTS_TEST_STORE_KEY "ttstest"
#define YKV_STT_TEST_STORE_KEY "stttest"
#define YKV_LLM_TEST_URL_MAX APP_CONFIG_BASE_URL_MAX
#define YKV_LLM_TEST_MODEL_MAX APP_CONFIG_MODEL_ID_MAX
#define YKV_LLM_TEST_MAX_HEADERS 8U
#define YKV_LLM_TEST_HEADER_NAME_MAX 48U
#define YKV_LLM_TEST_HEADER_VALUE_MAX APP_CONFIG_AUTH_VALUE_MAX
#define YKV_LLM_TEST_PROMPT_MAX 1000U
/* Optional system-role prompt stored with the LLM record. It is sent ahead of
 * the user message in every LLM request when non-empty; an empty value sends
 * only the user message. */
#define YKV_LLM_TEST_SYSTEM_PROMPT_MAX 2000U
#define YKV_LLM_TEST_TIMEOUT_MAX 600U
/* Extra request-body fields. The panel-managed keys (model, messages, stream,
 * input, voice, file, language, response_format, speed, temperature) are
 * rejected so a saved record cannot duplicate or override them. Values are
 * typed: string, number, boolean or a raw JSON value. */
#define YKV_LLM_TEST_MAX_EXTRAS 8U
#define YKV_LLM_TEST_EXTRA_NAME_MAX 48U
#define YKV_LLM_TEST_EXTRA_VALUE_MAX 256U
/* Device STT capture ends after this much silence once speech started. The
 * industry turn-end defaults sit around 400-700 ms (OpenAI Realtime 500 ms,
 * LiveKit 500 ms, Azure ~500 ms), so 600 ms is the shipped default and the
 * value stays adjustable from the panel within these bounds. */
#define YKV_LLM_TEST_SILENCE_MIN_MS 300U
#define YKV_LLM_TEST_SILENCE_MAX_MS 2000U
#define YKV_LLM_TEST_SILENCE_DEFAULT_MS 600U
#define YKV_TTS_TEST_PROMPT_MAX APP_CONFIG_TEXT_MAX
#define YKV_LLM_TEST_JSON_MAX 12288U
#define YKV_LLM_TEST_PUBLIC_JSON_MAX 12288U

typedef struct {
    char name[YKV_LLM_TEST_HEADER_NAME_MAX + 1U];
    char value[YKV_LLM_TEST_HEADER_VALUE_MAX + 1U];
} ykv_llm_test_header_t;

typedef enum {
    YKV_LLM_TEST_EXTRA_STRING = 0,
    YKV_LLM_TEST_EXTRA_NUMBER,
    YKV_LLM_TEST_EXTRA_BOOLEAN,
    YKV_LLM_TEST_EXTRA_JSON,
} ykv_llm_test_extra_type_t;

typedef struct {
    char name[YKV_LLM_TEST_EXTRA_NAME_MAX + 1U];
    char value[YKV_LLM_TEST_EXTRA_VALUE_MAX + 1U];
    uint8_t type;
} ykv_llm_test_extra_t;

typedef struct {
    uint32_t schema;
    char base_url[YKV_LLM_TEST_URL_MAX + 1U];
    char model_id[YKV_LLM_TEST_MODEL_MAX + 1U];
    char voice_id[APP_CONFIG_VOICE_ID_MAX + 1U];
    char language[APP_CONFIG_LANGUAGE_MAX + 1U];
    char system_prompt[YKV_LLM_TEST_SYSTEM_PROMPT_MAX + 1U];
    uint16_t timeout_s;
    uint16_t silence_ms;
    size_t header_count;
    ykv_llm_test_header_t headers[YKV_LLM_TEST_MAX_HEADERS];
    size_t extra_count;
    ykv_llm_test_extra_t extras[YKV_LLM_TEST_MAX_EXTRAS];
} ykv_llm_test_config_t;

/* System-prompt text: empty/absent is allowed; otherwise strict UTF-8 within
 * YKV_LLM_TEST_SYSTEM_PROMPT_MAX bytes, C0 controls limited to TAB/LF/CR. */
bool ykv_llm_test_system_prompt_valid(const char *text);

/* Extra-field validation shared by the POST path and stored-record checks. */
bool ykv_llm_test_extra_name_valid(const char *name);
bool ykv_llm_test_extra_value_valid(uint8_t type, const char *value);
bool ykv_llm_test_extra_reserved(const char *name);
bool ykv_llm_test_extras_valid(const ykv_llm_test_config_t *config);

void ykv_llm_test_defaults(ykv_llm_test_config_t *config);
void ykv_llm_test_wipe(ykv_llm_test_config_t *config);

/* Effective silence-based end for device STT capture: the stored value when it
 * is inside the accepted range, otherwise the default. */
uint16_t ykv_llm_test_silence_ms(const ykv_llm_test_config_t *config);

bool ykv_llm_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);
bool ykv_tts_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);
bool ykv_stt_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);

/* Merge/validate a portal POST. Missing fields retain the current value; an
 * empty header value retains the current value for that same header name.
 * Unknown fields, duplicate/invalid header names and CR/LF values are rejected.
 * On error candidate is restored to current. */
ykv_config_input_status_t ykv_llm_test_apply_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error);

/* Full JSON including secret header values, used only for plaintext NVS. */
bool ykv_llm_test_encode_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size);

/* Secret-free GET representation: header names and configured boolean only. */
bool ykv_llm_test_public_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size);

/* Strict {"input":"..."} parser for POST /api/llm-test/request. */
bool ykv_llm_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size);
/* Same parser for POST /api/tts-test/request (accepts a full LLM answer). */
bool ykv_tts_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size);

#ifdef __cplusplus
}
#endif
#endif

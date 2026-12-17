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
#define YKV_LLM_TEST_TIMEOUT_MAX 600U
#define YKV_TTS_TEST_PROMPT_MAX APP_CONFIG_TEXT_MAX
#define YKV_LLM_TEST_JSON_MAX 6144U
#define YKV_LLM_TEST_PUBLIC_JSON_MAX 1536U

typedef struct {
    char name[YKV_LLM_TEST_HEADER_NAME_MAX + 1U];
    char value[YKV_LLM_TEST_HEADER_VALUE_MAX + 1U];
} ykv_llm_test_header_t;

typedef struct {
    uint32_t schema;
    char base_url[YKV_LLM_TEST_URL_MAX + 1U];
    char model_id[YKV_LLM_TEST_MODEL_MAX + 1U];
    char voice_id[APP_CONFIG_VOICE_ID_MAX + 1U];
    char language[APP_CONFIG_LANGUAGE_MAX + 1U];
    uint16_t timeout_s;
    size_t header_count;
    ykv_llm_test_header_t headers[YKV_LLM_TEST_MAX_HEADERS];
} ykv_llm_test_config_t;

void ykv_llm_test_defaults(ykv_llm_test_config_t *config);
void ykv_llm_test_wipe(ykv_llm_test_config_t *config);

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

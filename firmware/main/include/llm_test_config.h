#ifndef YANKIVO_LLM_TEST_CONFIG_H
#define YANKIVO_LLM_TEST_CONFIG_H

/* Device-persisted LLM test-panel endpoint. The record is stored as JSON in
 * the dedicated plaintext nvs_test partition (explicitly accepted for the
 * trusted LAN); GET exposes header names only and never returns a header
 * value. */

#include "app_config.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YKV_LLM_TEST_SCHEMA_VERSION 1U
#define YKV_LLM_TEST_STORE_PARTITION "nvs_test"
#define YKV_LLM_TEST_STORE_NAMESPACE "testcfg"
#define YKV_LLM_TEST_STORE_KEY "llmtest"
#define YKV_TTS_TEST_STORE_KEY "ttstest"
#define YKV_STT_TEST_STORE_KEY "stttest"
#define YKV_LLM_TEST_URL_MAX APP_CONFIG_BASE_URL_MAX
#define YKV_LLM_TEST_MODEL_MAX APP_CONFIG_MODEL_ID_MAX
#define YKV_LLM_TEST_MAX_HEADERS 8U
#define YKV_LLM_TEST_HEADER_NAME_MAX 48U
#define YKV_LLM_TEST_HEADER_VALUE_MAX APP_CONFIG_AUTH_VALUE_MAX
/* Timeout is any positive integer second value representable by the stored
 * 16-bit seconds field (1..65535 s); the portal inputs have no min/max
 * attributes and there is no smaller panel or stored-record ceiling. */
#define YKV_LLM_TEST_TIMEOUT_MAX UINT16_MAX
#define YKV_LLM_TEST_TIMEOUT_DEFAULT 30U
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
/* Immediately after successful Voice HAT TTS teardown, listen for a new speech
 * turn without another wake word. followup_ms is the total observation window
 * including microphone warm-up, not a delayed-start offset nor a delay after
 * VAD settles. Zero disables multi-turn. Once speech starts, capture closes
 * after the separate silence_ms period, with the existing max capture bound.
 * New records default to 8 s (the established Continued Conversation baseline).
 * Older stored/backup records without this field retain legacy single-turn
 * behavior. Google documents approximately 8 s on one Continued Conversation
 * surface and up to 15 s on another.
 * https://support.google.com/assistant/answer/9249169?hl=en
 * https://support.google.com/googlenest/answer/7553572 */
#define YKV_LLM_TEST_FOLLOWUP_MIN_MS 0U
#define YKV_LLM_TEST_FOLLOWUP_MAX_MS 15000U
#define YKV_LLM_TEST_FOLLOWUP_DEFAULT_MS 8000U
#define YKV_LLM_TEST_FOLLOWUP_LEGACY_MS 0U
/* NVS storage budget. partitions.csv gives the dedicated `nvs_test`
 * partition 0x40000 = 256 KiB = sixty-four 4 KiB pages. `llmtest`, `ttstest`
 * and `stttest` share that partition; NVS writes a replacement blob version
 * before erasing the previous one, so one record is budgeted at at most 24 KiB
 * (six data pages plus the blob-index page). Three max-sized records plus one
 * replacement version need at most 28 pages, leaving ample room in the
 * shared partition for namespace entries and NVS's reserved free page.
 * There is no separate character limit on system_prompt or the user message:
 * a saved system prompt is bounded only by this JSON/NVS budget and request
 * text by the available heap budget at request time. */
#define YKV_LLM_TEST_NVS_PAGE_SIZE 4096U
#define YKV_LLM_TEST_JSON_MAX (24U * 1024U)
/* Public/GET view omits header values and adds the configured flag; allow the
 * small representation overhead beyond the stored-record budget. */
#define YKV_LLM_TEST_PUBLIC_JSON_MAX (YKV_LLM_TEST_JSON_MAX + 256U)
/* Prompt request body budget for POST /api/llm-test/request and
 * /api/tts-test/request, and the panel config POST ceiling. The request body is
 * copied once and the decoded prompt once more; 24 KiB keeps both plus the
 * outgoing request buffer inside the free heap observed on the board. There is
 * no character-count limit below this memory budget. */
#define YKV_LLM_TEST_REQUEST_BODY_MAX (24U * 1024U)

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
    /* Optional heap-owned UTF-8 system prompt. NULL with length 0 means no
     * system message. Allocated length is exactly system_prompt_length + 1. */
    char *system_prompt;
    size_t system_prompt_length;
    uint16_t timeout_s;
    uint16_t silence_ms;
    uint16_t followup_ms;
    size_t header_count;
    ykv_llm_test_header_t headers[YKV_LLM_TEST_MAX_HEADERS];
    size_t extra_count;
    ykv_llm_test_extra_t extras[YKV_LLM_TEST_MAX_EXTRAS];
} ykv_llm_test_config_t;

/* System-prompt text: NULL or empty is allowed and means no system message;
 * otherwise strict UTF-8 with C0 controls limited to TAB/LF/CR. There is no
 * fixed character limit in this validator; persistence is bounded by the NVS
 * JSON budget above and requests by the device heap budget. */
bool ykv_llm_test_system_prompt_valid(const char *text);

/* Extra-field validation shared by the POST path and stored-record checks. */
bool ykv_llm_test_extra_name_valid(const char *name);
bool ykv_llm_test_extra_value_valid(uint8_t type, const char *value);
bool ykv_llm_test_extra_reserved(const char *name);
bool ykv_llm_test_extras_valid(const ykv_llm_test_config_t *config);

/* Ownership contract: every config object is initialized with defaults()
 * before use (zero-initializes all fields, no allocations). Calling defaults()
 * on a live object would lose an owned system_prompt, so wipe() it first.
 * wipe() zeroes and frees the owned prompt, then zeroes the whole struct;
 * after wipe() the object can be initialized with defaults() again. */
void ykv_llm_test_defaults(ykv_llm_test_config_t *config);
void ykv_llm_test_wipe(ykv_llm_test_config_t *config);

/* Empty/NULL-safe accessors; returns "" when unset. set() deep-copies text
 * (NULL clears), rejects invalid text and leaves the old value unchanged on
 * failure. config must already be initialized. */
const char *ykv_llm_test_system_prompt(const ykv_llm_test_config_t *config);
bool ykv_llm_test_set_system_prompt(ykv_llm_test_config_t *config,
                                    const char *text);

/* Effective silence-based end for device STT capture: the stored value when it
 * is inside the accepted range, otherwise the default. */
uint16_t ykv_llm_test_silence_ms(const ykv_llm_test_config_t *config);

/* Effective post-playback beginning-of-speech window; invalid stored values
 * fail-safe to the new default, while JSON input strictly enforces 0..15000. */
uint16_t ykv_llm_test_followup_ms(const ykv_llm_test_config_t *config);

/* allow_insecure_http is a legacy compatibility parameter and is ignored:
 * the validator accepts both http:// and https:// for exact /v1 base URLs. */
bool ykv_llm_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);
bool ykv_tts_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);
bool ykv_stt_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http);

/* Merge/validate a portal POST. current and candidate must both be initialized
 * with defaults(); candidate may alias current. Missing fields retain the
 * current value; an empty header value retains the current value for that
 * same header name. Unknown fields, duplicate/invalid header names and CR/LF
 * values are rejected. On error candidate is restored to a deep copy of
 * current. Any previous owned prompt in candidate is released. */
ykv_config_input_status_t ykv_llm_test_apply_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error);

/* NVS receipt relay: parses an existing stored record with the same numeric
 * timeout contract as the portal POST path. */
ykv_config_input_status_t ykv_llm_test_apply_stored_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error);

/* Upper-bound JSON size including trailing NUL, or 0 on invalid/overflow.
 * public_view=true produces the secret-free GET form; false the full NVS form. */
size_t ykv_llm_test_json_size(const ykv_llm_test_config_t *config,
                              bool public_view);

/* Full JSON including secret header values, used only for plaintext NVS. */
bool ykv_llm_test_encode_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size);

/* One combined plaintext backup document. The outer object carries the
 * schema-4 appcfg backup object plus the three optional test-panel records:
 *   {"schema":4,"appcfg":{...},"llmtest":{...}|null,
 *    "ttstest":{...}|null,"stttest":{...}|null}
 * The test-record parts are full stored JSON objects (ykv_llm_test_encode_json)
 * or absent when the record does not exist. This file is deliberately the
 * plaintext secret backup format, not a public GET view. */
#define YKV_BACKUP_JSON_MAX (3U * YKV_LLM_TEST_JSON_MAX + APP_CONFIG_POST_MAX + 512U)

typedef struct {
    const char *appcfg_json;
    size_t appcfg_length;
    const char *llmtest_json;
    size_t llmtest_length; /* 0 means the record is absent (JSON null). */
    const char *ttstest_json;
    size_t ttstest_length;
    const char *stttest_json;
    size_t stttest_length;
} ykv_backup_parts_t;

size_t ykv_backup_json_size(const ykv_backup_parts_t *parts);
bool ykv_backup_json(const ykv_backup_parts_t *parts,
                     char *output, size_t output_size);

typedef struct {
    const char *appcfg;
    size_t appcfg_length;
    const char *llmtest;
    size_t llmtest_length; /* 0 means JSON null / record absent. */
    const char *ttstest;
    size_t ttstest_length;
    const char *stttest;
    size_t stttest_length;
} ykv_backup_document_t;

/* Strictly splits a combined backup document into slices that reference the
 * caller's body buffer. Unknown/duplicate/missing outer members and malformed
 * JSON are rejected; each inner slice is then validated by its own existing
 * parser/validator. */
bool ykv_backup_parse_json(const char *body, size_t body_length,
                           ykv_backup_document_t *document,
                           ykv_config_input_error_t *error);

/* Secret-free GET representation: header names and configured boolean only. */
bool ykv_llm_test_public_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size);

/* Strict {"input":"..."} parser for POST /api/llm-test/request. No character
 * limit is applied here; output_size (sized from the request body/heap budget)
 * is the only bound. */
bool ykv_llm_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size);
/* Same parser for POST /api/tts-test/request (accepts a full LLM answer). */
bool ykv_tts_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size);

#ifdef __cplusplus
}
#endif
#endif

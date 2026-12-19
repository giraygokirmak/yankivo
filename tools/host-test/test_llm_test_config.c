/* HOST-UNIT evidence only for LLM test-panel config JSON validation and the
 * secret-free public view. No device NVS or upstream I/O is exercised. */
#include "llm_test_config.h"
#include "json_protocol.h"
#include "unity.h"

#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static char *alloc_buffer(size_t size)
{
    char *buffer = (char *)malloc(size);
    TEST_ASSERT_NOT_NULL(buffer);
    return buffer;
}

static ykv_config_input_status_t apply_ok(const ykv_llm_test_config_t *current,
                                          const char *body, bool allow,
                                          ykv_llm_test_config_t *candidate)
{
    ykv_config_input_error_t error = {0};
    const ykv_config_input_status_t result = ykv_llm_test_apply_json(
        current, body, strlen(body), allow, candidate, &error);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK, error.status);
    TEST_ASSERT_NULL(error.field);
    return result;
}

static void test_defaults_and_apply_public_json(void)
{
    ykv_llm_test_config_t current;
    ykv_llm_test_config_t candidate;
    ykv_llm_test_defaults(&current);
    TEST_ASSERT_EQUAL_UINT16(30U, current.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(600U, current.silence_ms);
    TEST_ASSERT_EQUAL_UINT16(600U, ykv_llm_test_silence_ms(&current));
    TEST_ASSERT_EQUAL_STRING("tr", current.language);
    TEST_ASSERT_NULL(current.system_prompt);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)current.system_prompt_length);
    TEST_ASSERT_EQUAL_STRING("", ykv_llm_test_system_prompt(&current));
    TEST_ASSERT_FALSE(ykv_llm_test_config_valid(&current, false));

    const char *body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"gpt-test\","
        "\"timeout_s\":45,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer llm-test-canary-9\"},"
        "{\"name\":\"X-Trace\",\"value\":\"trace-1\"}]}";
    ykv_llm_test_defaults(&candidate);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, body, false, &candidate));
    TEST_ASSERT_EQUAL_STRING("https://api.example.com/v1", candidate.base_url);
    TEST_ASSERT_EQUAL_STRING("gpt-test", candidate.model_id);
    TEST_ASSERT_EQUAL_UINT16(45U, candidate.timeout_s);
    TEST_ASSERT_EQUAL_UINT32(2U, (uint32_t)candidate.header_count);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9",
                             candidate.headers[0].value);

    char *public_json = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&candidate, public_json,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NULL(strstr(public_json, "canary"));
    TEST_ASSERT_NULL(strstr(public_json, "trace-1"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"Authorization\""));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"X-Trace\""));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"configured\":true"));
    const size_t public_size = ykv_llm_test_json_size(&candidate, true);
    TEST_ASSERT_TRUE(public_size == strlen(public_json) + 1U);
    char *exact_public = (char *)malloc(public_size);
    TEST_ASSERT_NOT_NULL(exact_public);
    if (exact_public != NULL) {
        TEST_ASSERT_TRUE(ykv_llm_test_public_json(&candidate, exact_public,
                                                  public_size));
        TEST_ASSERT_EQUAL_STRING(public_json, exact_public);
        TEST_ASSERT_FALSE(ykv_llm_test_public_json(&candidate, exact_public,
                                                   public_size - 1U));
    }
    free(exact_public);
    free(public_json);

    char *stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&candidate, stored,
                                              YKV_LLM_TEST_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(stored, "llm-test-canary-9"));
    ykv_llm_test_config_t restored;
    ykv_llm_test_defaults(&restored);
    ykv_config_input_error_t error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&restored, stored, strlen(stored), true,
                                &restored, &error));
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9", restored.headers[0].value);
    free(stored);

    /* Empty value retains the same saved header; omitting headers clears none
     * only if the array is omitted, while an empty array removes all headers. */
    const char *retain =
        "{\"headers\":[{\"name\":\"authorization\",\"value\":\"\"}]}";
    ykv_llm_test_config_t updated;
    ykv_llm_test_defaults(&updated);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&candidate, retain, false, &updated));
    TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)updated.header_count);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9",
                             updated.headers[0].value);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&candidate, "{\"headers\":[]}", false, &updated));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)updated.header_count);

    /* HTTP base URLs are accepted by the test panels without requiring the
     * legacy insecure-HTTP flag; canonical /v1 rules still apply. */
    const char *plain =
        "{\"base_url\":\"http://192.168.2.10:2099/v1\",\"model_id\":\"auto\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, plain, false, &candidate));
    TEST_ASSERT_EQUAL_STRING("http://192.168.2.10:2099/v1", candidate.base_url);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, plain, true, &candidate));
    const char *plain_slash =
        "{\"base_url\":\"http://192.168.2.10:2099/v1/\",\"model_id\":\"auto\"}";
    ykv_config_input_error_t insecure_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL,
        ykv_llm_test_apply_json(&current, plain_slash, strlen(plain_slash), false,
                                &candidate, &insecure_error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL, insecure_error.status);
    TEST_ASSERT_EQUAL_STRING("base_url", insecure_error.field);

    /* TTS reuses the record but additionally requires a visible voice id. */
    TEST_ASSERT_FALSE(ykv_tts_test_config_valid(&candidate, true));
    const char *tts_body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"tts-1\","
        "\"voice_id\":\"alloy\",\"timeout_s\":30,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer tts-canary-7\"}]}";
    ykv_llm_test_config_t tts;
    ykv_llm_test_defaults(&tts);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, tts_body, false, &tts));
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&tts, false));
    TEST_ASSERT_EQUAL_STRING("alloy", tts.voice_id);
    char *tts_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&tts, tts_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NULL(strstr(tts_public, "tts-canary-7"));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"voice_id\":\"alloy\""));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"Authorization\""));
    free(tts_public);

    /* STT reuses the record with a visible language and hides secrets too. */
    const char *stt_body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"whisper-1\","
        "\"language\":\"en\",\"timeout_s\":90,\"silence_ms\":450,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer stt-canary-3\"}]}";
    ykv_llm_test_config_t stt;
    ykv_llm_test_defaults(&stt);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, stt_body, false, &stt));
    TEST_ASSERT_TRUE(ykv_stt_test_config_valid(&stt, false));
    TEST_ASSERT_EQUAL_STRING("en", stt.language);
    TEST_ASSERT_EQUAL_UINT16(450U, stt.silence_ms);
    TEST_ASSERT_EQUAL_UINT16(450U, ykv_llm_test_silence_ms(&stt));
    char *stt_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&stt, stt_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NULL(strstr(stt_public, "stt-canary-3"));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"language\":\"en\""));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"silence_ms\":450"));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"Authorization\""));
    free(stt_public);
    char *stt_stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&stt, stt_stored,
                                              YKV_LLM_TEST_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(stt_stored, "stt-canary-3"));
    TEST_ASSERT_NOT_NULL(strstr(stt_stored, "\"language\":\"en\""));
    ykv_llm_test_config_t stt_restored;
    ykv_llm_test_defaults(&stt_restored);
    ykv_config_input_error_t restore_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&stt_restored, stt_stored, strlen(stt_stored),
                                true, &stt_restored, &restore_error));
    TEST_ASSERT_EQUAL_STRING("en", stt_restored.language);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-3",
                             stt_restored.headers[0].value);
    TEST_ASSERT_EQUAL_UINT16(450U, stt_restored.silence_ms);
    free(stt_stored);

    /* Stored silence values outside the range fall back to the shipped
     * default instead of ending the capture on the first block. */
    ykv_llm_test_config_t clamped;
    ykv_llm_test_defaults(&clamped);
    clamped.silence_ms = 0U;
    TEST_ASSERT_EQUAL_UINT16(600U, ykv_llm_test_silence_ms(&clamped));
    clamped.silence_ms = YKV_LLM_TEST_SILENCE_MAX_MS + 1U;
    TEST_ASSERT_EQUAL_UINT16(600U, ykv_llm_test_silence_ms(&clamped));
    clamped.silence_ms = YKV_LLM_TEST_SILENCE_MIN_MS;
    TEST_ASSERT_EQUAL_UINT16(YKV_LLM_TEST_SILENCE_MIN_MS,
                             ykv_llm_test_silence_ms(&clamped));
    clamped.silence_ms = YKV_LLM_TEST_SILENCE_MAX_MS;
    TEST_ASSERT_EQUAL_UINT16(YKV_LLM_TEST_SILENCE_MAX_MS,
                             ykv_llm_test_silence_ms(&clamped));

    /* Extra request-body fields keep their type and round-trip through NVS
     * JSON; omitting the array retains it and an empty array clears it. */
    const char *extra_body =
        "{\"extras\":["
        "{\"name\":\"user\",\"type\":\"string\",\"value\":\"yankivo/esp32/main\"},"
        "{\"name\":\"max_completion_tokens\",\"type\":\"number\",\"value\":\"900\"},"
        "{\"name\":\"store\",\"type\":\"boolean\",\"value\":\"false\"},"
        "{\"name\":\"stream_options\",\"type\":\"json\",\"value\":\"{}\"}"
        "]}";
    ykv_llm_test_config_t with_extras;
    ykv_llm_test_defaults(&with_extras);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&stt, extra_body, false, &with_extras));
    TEST_ASSERT_EQUAL_UINT32(4U, (uint32_t)with_extras.extra_count);
    TEST_ASSERT_EQUAL_STRING("user", with_extras.extras[0].name);
    TEST_ASSERT_EQUAL_UINT8(YKV_LLM_TEST_EXTRA_STRING, with_extras.extras[0].type);
    TEST_ASSERT_EQUAL_STRING("yankivo/esp32/main", with_extras.extras[0].value);
    TEST_ASSERT_EQUAL_UINT8(YKV_LLM_TEST_EXTRA_NUMBER, with_extras.extras[1].type);
    TEST_ASSERT_EQUAL_UINT8(YKV_LLM_TEST_EXTRA_BOOLEAN, with_extras.extras[2].type);
    TEST_ASSERT_EQUAL_UINT8(YKV_LLM_TEST_EXTRA_JSON, with_extras.extras[3].type);
    TEST_ASSERT_TRUE(ykv_llm_test_extras_valid(&with_extras));
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&with_extras, false));
    char *extras_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&with_extras, extras_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"name\":\"user\""));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"type\":\"number\""));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"value\":\"900\""));
    free(extras_public);
    char *extras_stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&with_extras, extras_stored,
                                              YKV_LLM_TEST_JSON_MAX));
    ykv_llm_test_config_t extras_restored;
    ykv_llm_test_defaults(&extras_restored);
    ykv_config_input_error_t extras_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&extras_restored, extras_stored,
                                strlen(extras_stored), true, &extras_restored,
                                &extras_error));
    TEST_ASSERT_EQUAL_UINT32(4U, (uint32_t)extras_restored.extra_count);
    TEST_ASSERT_EQUAL_STRING("stream_options", extras_restored.extras[3].name);
    TEST_ASSERT_EQUAL_STRING("{}", extras_restored.extras[3].value);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&with_extras, "{}", false, &extras_restored));
    TEST_ASSERT_EQUAL_UINT32(4U, (uint32_t)extras_restored.extra_count);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&with_extras, "{\"extras\":[]}", false, &extras_restored));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)extras_restored.extra_count);
    free(extras_stored);

    /* Panel/POST timeout contract is 1..120 s, default 30 s, matching
     * schema-4 appcfg; the stored record validator still accepts up to 600 s
     * for historical NVS receipts. */
    ykv_llm_test_config_t long_tts;
    ykv_llm_test_defaults(&long_tts);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&tts, "{\"timeout_s\":120}", false, &long_tts));
    TEST_ASSERT_EQUAL_UINT16(120U, long_tts.timeout_s);
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&long_tts, false));
    const char *stored_600 =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"tts-1\","
        "\"voice_id\":\"alloy\",\"timeout_s\":600}";
    ykv_llm_test_config_t historical;
    ykv_llm_test_defaults(&historical);
    ykv_config_input_error_t historical_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&tts, stored_600, strlen(stored_600),
                                       false, &historical, &historical_error));
    TEST_ASSERT_EQUAL_UINT16(600U, historical.timeout_s);
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&historical, false));

    /* System prompt: optional, preserved when omitted, clearable, round-trips
     * through NVS encode/public JSON, and appears in the public view. */
    const char *system_body =
        "{\"system_prompt\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\\n"
        "Sat\u0131r 2\"}";
    ykv_llm_test_config_t with_system;
    ykv_llm_test_defaults(&with_system);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, system_body, false, &with_system));
    TEST_ASSERT_EQUAL_STRING("K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\nSat\u0131r 2",
                             with_system.system_prompt);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)strlen(with_system.system_prompt),
                             (uint32_t)with_system.system_prompt_length);
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&with_system, false));
    char *system_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&with_system, system_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(system_public, "\"system_prompt\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\\nSat\u0131r 2\""));
    TEST_ASSERT_NULL(strstr(system_public, "llm-test-canary-9"));
    free(system_public);
    char *system_stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&with_system, system_stored,
                                              YKV_LLM_TEST_JSON_MAX));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)strlen(system_stored) + 1U,
                             (uint32_t)ykv_llm_test_json_size(&with_system, false));
    ykv_llm_test_config_t system_restored;
    ykv_llm_test_defaults(&system_restored);
    ykv_config_input_error_t system_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&system_restored, system_stored,
                                strlen(system_stored), true, &system_restored,
                                &system_error));
    TEST_ASSERT_EQUAL_STRING(with_system.system_prompt,
                             system_restored.system_prompt);
    free(system_stored);
    /* Omitting system_prompt keeps it; an empty string clears it. */
    ykv_llm_test_config_t system_kept;
    ykv_llm_test_defaults(&system_kept);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&with_system, "{}", false, &system_kept));
    TEST_ASSERT_EQUAL_STRING(with_system.system_prompt,
                             system_kept.system_prompt);
    TEST_ASSERT_TRUE(system_kept.system_prompt != with_system.system_prompt);
    ykv_llm_test_config_t system_cleared;
    ykv_llm_test_defaults(&system_cleared);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&with_system, "{\"system_prompt\":\"\"}", false, &system_cleared));
    TEST_ASSERT_EQUAL_STRING("", ykv_llm_test_system_prompt(&system_cleared));
    TEST_ASSERT_NULL(system_cleared.system_prompt);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)system_cleared.system_prompt_length);
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&system_cleared, false));

    /* System prompt is bounded only by the POST JSON/NVS budget, not by an
     * arbitrary character count. The exact-budget body is accepted; one byte
     * over the JSON budget is rejected as TOO_LARGE on the body field. */
    const size_t prefix_length = sizeof("{\"system_prompt\":\"") - 1U;
    const size_t max_prompt = YKV_LLM_TEST_JSON_MAX - prefix_length - 2U;
    char *system_max_body = (char *)malloc(YKV_LLM_TEST_JSON_MAX + 2U);
    TEST_ASSERT_NOT_NULL(system_max_body);
    if (system_max_body != NULL) {
        memcpy(system_max_body, "{\"system_prompt\":\"", prefix_length);
        memset(system_max_body + prefix_length, 's', max_prompt);
        memcpy(system_max_body + prefix_length + max_prompt, "\"}", 2U);
        const size_t max_pos = prefix_length + max_prompt + 2U;
        TEST_ASSERT_EQUAL_UINT32((uint32_t)YKV_LLM_TEST_JSON_MAX,
                                 (uint32_t)max_pos);
        ykv_llm_test_config_t system_max;
        ykv_llm_test_defaults(&system_max);
        ykv_config_input_error_t max_error = {0};
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
            ykv_llm_test_apply_json(&tts, system_max_body, max_pos, false,
                                    &system_max, &max_error));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)max_prompt,
                                 (uint32_t)strlen(system_max.system_prompt));
        TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&system_max, false));

        /* One byte over the budget. */
        memcpy(system_max_body, "{\"system_prompt\":\"", prefix_length);
        memset(system_max_body + prefix_length, 's', max_prompt + 1U);
        memcpy(system_max_body + prefix_length + max_prompt + 1U, "\"}", 2U);
        const size_t over_pos = prefix_length + max_prompt + 1U + 2U;
        ykv_llm_test_config_t system_too_long;
        ykv_llm_test_defaults(&system_too_long);
        ykv_config_input_error_t long_error = {0};
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_TOO_LARGE,
            ykv_llm_test_apply_json(&tts, system_max_body, over_pos,
                                    false, &system_too_long, &long_error));
        TEST_ASSERT_EQUAL_STRING("body", long_error.field);
        TEST_ASSERT_NULL(system_too_long.system_prompt);
        ykv_llm_test_wipe(&system_max);
        ykv_llm_test_wipe(&system_too_long);
    }
    free(system_max_body);

    /* A candidate whose stored JSON exactly fills the NVS budget must be
     * encodable and restorable; the POST-body budget above is independent. */
    ykv_llm_test_config_t exact_cfg;
    ykv_llm_test_defaults(&exact_cfg);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&tts, "{}", false, &exact_cfg));
    const size_t exact_base_size = ykv_llm_test_json_size(&exact_cfg, false);
    TEST_ASSERT_TRUE(exact_base_size > 0U &&
                     exact_base_size < YKV_LLM_TEST_JSON_MAX);
    const size_t exact_prompt_length =
        YKV_LLM_TEST_JSON_MAX - exact_base_size;
    char *exact_prompt = alloc_buffer(exact_prompt_length + 1U);
    memset(exact_prompt, 'e', exact_prompt_length);
    exact_prompt[exact_prompt_length] = '\0';
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&exact_cfg, exact_prompt));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)YKV_LLM_TEST_JSON_MAX,
                             (uint32_t)ykv_llm_test_json_size(&exact_cfg,
                                                             false));
    char *exact_stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&exact_cfg, exact_stored,
                                              YKV_LLM_TEST_JSON_MAX));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(YKV_LLM_TEST_JSON_MAX - 1U),
                             (uint32_t)strlen(exact_stored));
    /* Probe one byte short in a separate buffer: a failed preallocated print
     * may have written a partial prefix into its output. */
    char *exact_short = alloc_buffer(YKV_LLM_TEST_JSON_MAX - 1U);
    TEST_ASSERT_FALSE(ykv_llm_test_encode_json(&exact_cfg, exact_short,
                                               YKV_LLM_TEST_JSON_MAX - 1U));
    free(exact_short);
    ykv_llm_test_config_t exact_restored;
    ykv_llm_test_defaults(&exact_restored);
    ykv_config_input_error_t exact_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&exact_restored, exact_stored,
                                       strlen(exact_stored), true,
                                       &exact_restored, &exact_error));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)exact_prompt_length,
                             (uint32_t)exact_restored.system_prompt_length);
    TEST_ASSERT_EQUAL_STRING(exact_prompt, exact_restored.system_prompt);
    ykv_llm_test_wipe(&exact_restored);
    ykv_llm_test_wipe(&exact_cfg);
    free(exact_stored);
    free(exact_prompt);

    /* An 18,606-character prompt (the regression that previously failed panel
     * save) round-trips through apply, GET/public JSON, stored JSON and the
     * outgoing LLM request body. */
    const size_t long_length = 18606U;
    char *long_prompt_text = (char *)malloc(long_length + 1U);
    char *long_prompt_body = (char *)malloc(long_length + 32U);
    TEST_ASSERT_NOT_NULL(long_prompt_text);
    TEST_ASSERT_NOT_NULL(long_prompt_body);
    if (long_prompt_text != NULL && long_prompt_body != NULL) {
        memset(long_prompt_text, 'p', long_length);
        long_prompt_text[long_length] = '\0';
        memcpy(long_prompt_body, "{\"system_prompt\":\"", prefix_length);
        memcpy(long_prompt_body + prefix_length, long_prompt_text, long_length);
        memcpy(long_prompt_body + prefix_length + long_length, "\"}", 2U);
        const size_t body_length = prefix_length + long_length + 2U;
        ykv_llm_test_config_t long_cfg;
        ykv_llm_test_defaults(&long_cfg);
        ykv_config_input_error_t long_cfg_error = {0};
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
            ykv_llm_test_apply_json(&tts, long_prompt_body, body_length, false,
                                    &long_cfg, &long_cfg_error));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length,
                                 (uint32_t)long_cfg.system_prompt_length);
        const size_t public_size = ykv_llm_test_json_size(&long_cfg, true);
        TEST_ASSERT_TRUE(public_size > long_length &&
                         public_size <= YKV_LLM_TEST_PUBLIC_JSON_MAX);
        char *long_public = (char *)malloc(public_size);
        TEST_ASSERT_NOT_NULL(long_public);
        if (long_public != NULL) {
            TEST_ASSERT_TRUE(ykv_llm_test_public_json(&long_cfg, long_public,
                                                      public_size));
            TEST_ASSERT_NOT_NULL(strstr(long_public, long_prompt_text));
            TEST_ASSERT_NULL(strstr(long_public, "tts-canary-7"));
        }
        free(long_public);
        const size_t stored_size = ykv_llm_test_json_size(&long_cfg, false);
        TEST_ASSERT_TRUE(stored_size > 0U && stored_size <= YKV_LLM_TEST_JSON_MAX);
        char *long_stored = (char *)malloc(stored_size);
        TEST_ASSERT_NOT_NULL(long_stored);
        if (long_stored != NULL) {
            TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&long_cfg, long_stored,
                                                      stored_size));
            TEST_ASSERT_NOT_NULL(strstr(long_stored, long_prompt_text));
            ykv_llm_test_config_t long_restored;
            ykv_llm_test_defaults(&long_restored);
            ykv_config_input_error_t long_restore_error = {0};
            TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                ykv_llm_test_apply_stored_json(&long_restored, long_stored,
                                               strlen(long_stored), true,
                                               &long_restored,
                                               &long_restore_error));
            TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length,
                                     (uint32_t)long_restored.system_prompt_length);
            TEST_ASSERT_EQUAL_STRING(long_prompt_text,
                                     long_restored.system_prompt);
            ykv_llm_test_wipe(&long_restored);
        }
        free(long_stored);

        const size_t request_size = ykv_json_llm_request_size(
            "gpt-test", long_cfg.system_prompt, "Merhaba", NULL, 0U);
        TEST_ASSERT_TRUE(request_size > long_length);
        char *request = (char *)malloc(request_size);
        TEST_ASSERT_NOT_NULL(request);
        if (request != NULL) {
            const size_t request_n = ykv_json_write_llm_request(
                "gpt-test", long_cfg.system_prompt, "Merhaba", NULL, 0U,
                request, request_size);
            TEST_ASSERT_EQUAL_UINT32((uint32_t)(request_size - 1U),
                                     (uint32_t)request_n);
            TEST_ASSERT_NOT_NULL(strstr(request, long_prompt_text));
            TEST_ASSERT_NOT_NULL(strstr(request, "\"role\":\"user\",\"content\":\"Merhaba\""));
        }
        free(request);
        ykv_llm_test_wipe(&long_cfg);
    }
    free(long_prompt_text);
    free(long_prompt_body);

    /* The saved system prompt becomes the leading system message in the
     * request body; the user message stays the panel input/transcript. */
    char request[4096];
    const size_t request_n = ykv_json_write_llm_request(
        "gpt-test", with_system.system_prompt, "Merhaba", NULL, 0U,
        request, sizeof(request));
    TEST_ASSERT_NOT_EQUAL_UINT(0U, (unsigned)request_n);
    TEST_ASSERT_NOT_NULL(strstr(request,
        "\"messages\":[{\"role\":\"system\",\"content\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\\nSat\u0131r 2\"},"
        "{\"role\":\"user\",\"content\":\"Merhaba\"}]"));

    ykv_llm_test_wipe(&system_cleared);
    ykv_llm_test_wipe(&system_kept);
    ykv_llm_test_wipe(&system_restored);
    ykv_llm_test_wipe(&with_system);
    ykv_llm_test_wipe(&long_tts);
    ykv_llm_test_wipe(&extras_restored);
    ykv_llm_test_wipe(&with_extras);
    ykv_llm_test_wipe(&clamped);
    ykv_llm_test_wipe(&stt_restored);
    ykv_llm_test_wipe(&stt);
    ykv_llm_test_wipe(&tts);
    ykv_llm_test_wipe(&updated);
    ykv_llm_test_wipe(&restored);
    ykv_llm_test_wipe(&candidate);
    ykv_llm_test_wipe(&current);
}

static void test_system_prompt_setter_and_validation(void)
{
    ykv_llm_test_config_t config;
    ykv_llm_test_defaults(&config);
    TEST_ASSERT_TRUE(ykv_llm_test_system_prompt_valid(NULL));
    TEST_ASSERT_TRUE(ykv_llm_test_system_prompt_valid(""));
    TEST_ASSERT_TRUE(ykv_llm_test_system_prompt_valid("a\tb\nc\rd"));
    TEST_ASSERT_TRUE(ykv_llm_test_system_prompt_valid("T\u00fcrk\u00e7e \u00e7\u015f\u011f\u00fc\u00f6\u0131\u0130"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("a\x01" "b"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("a\x1f" "b"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("a\x7f" "b"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("\xc0\x80"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("\xed\xa0\x80"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("\xe2\x82"));
    TEST_ASSERT_FALSE(ykv_llm_test_system_prompt_valid("\xf4\x90\x80\x80"));

    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, "Sistem"));
    TEST_ASSERT_EQUAL_STRING("Sistem", config.system_prompt);
    TEST_ASSERT_EQUAL_UINT32(6U, (uint32_t)config.system_prompt_length);
    TEST_ASSERT_TRUE(config.system_prompt != NULL);
    /* Invalid replacement leaves the previous prompt untouched. */
    TEST_ASSERT_FALSE(ykv_llm_test_set_system_prompt(&config, "a\x7f" "b"));
    TEST_ASSERT_EQUAL_STRING("Sistem", config.system_prompt);
    /* NULL or empty clears safely. */
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, ""));
    TEST_ASSERT_NULL(config.system_prompt);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)config.system_prompt_length);
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, "x"));
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, NULL));
    TEST_ASSERT_NULL(config.system_prompt);
    TEST_ASSERT_EQUAL_STRING("", ykv_llm_test_system_prompt(&config));
    TEST_ASSERT_EQUAL_STRING("", ykv_llm_test_system_prompt(NULL));
    TEST_ASSERT_FALSE(ykv_llm_test_set_system_prompt(NULL, "x"));
    ykv_llm_test_wipe(&config);
}

static void test_rejections(void)
{
    ykv_llm_test_config_t current;
    ykv_llm_test_config_t candidate;
    ykv_config_input_error_t error = {0};
    ykv_llm_test_defaults(&current);
    ykv_llm_test_defaults(&candidate);
    const char *base =
        "\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"";
    const char *bodies[] = {
        "{\"base_url\":\"https://api.example.com/v2\",\"model_id\":\"m\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":0}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":121}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":299}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":2001}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":600.5}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":\"600\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"stream\",\"type\":\"string\",\"value\":\"x\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"user\",\"type\":\"string\",\"value\":\"a\"},"
        "{\"name\":\"USER\",\"type\":\"string\",\"value\":\"b\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"user name\",\"type\":\"string\",\"value\":\"a\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"number\",\"value\":\"9e\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"boolean\",\"value\":\"yes\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"json\",\"value\":\"{oops}\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"string\",\"value\":\"a\\nb\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"string\",\"value\":\"\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"array\",\"value\":\"[]\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x\",\"type\":\"string\",\"value\":\"1\",\"extra\":1}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"x1\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x2\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x3\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x4\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x5\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x6\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x7\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x8\",\"type\":\"string\",\"value\":\"1\"},"
        "{\"name\":\"x9\",\"type\":\"string\",\"value\":\"1\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"language\":\"\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"language\":\"t r\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"language\":\"toolong99\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"system_prompt\":1}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"system_prompt\":\"a\\u0001b\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"system_prompt\":\"a\\u007fb\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"system_prompt\":\"a\",\"system_prompt\":\"b\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extra\":1}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"Content-Type\",\"value\":\"x\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"Bad Name\",\"value\":\"x\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"Authorization\",\"value\":\"Bearer x\\r\\nY: z\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"X-A\",\"value\":\"1\"},{\"name\":\"x-a\",\"value\":\"2\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"Authorization\",\"value\":\"Bearer a\"},"
        "{\"name\":\"authorization\",\"value\":\"Bearer b\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"X-New\",\"value\":\"\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\","
        "\"headers\":[{\"name\":\"X-A\",\"value\":\"1\"},{\"name\":\"X-B\",\"value\":\"2\"},"
        "{\"name\":\"X-C\",\"value\":\"3\"},{\"name\":\"X-D\",\"value\":\"4\"},"
        "{\"name\":\"X-E\",\"value\":\"5\"},{\"name\":\"X-F\",\"value\":\"6\"},"
        "{\"name\":\"X-G\",\"value\":\"7\"},{\"name\":\"X-H\",\"value\":\"8\"},"
        "{\"name\":\"X-I\",\"value\":\"9\"}]}",
    };
    for (size_t i = 0U; i < sizeof(bodies) / sizeof(bodies[0]); ++i) {
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
            ykv_llm_test_apply_json(&current, bodies[i], strlen(bodies[i]),
                                    true, &candidate, &error));
        TEST_ASSERT_EQUAL_INT(0, (int)ykv_llm_test_public_json(
            &candidate, (char[8]){0}, 8U));
    }
    /* Rejected system_prompt type/duplicate/control errors report the field. */
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_TYPE,
        ykv_llm_test_apply_json(&current,
            "{\"system_prompt\":1}", strlen("{\"system_prompt\":1}"),
            true, &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("system_prompt", error.field);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_UNKNOWN_FIELD,
        ykv_llm_test_apply_json(&current,
            "{\"system_prompt\":\"a\",\"system_prompt\":\"b\"}",
            strlen("{\"system_prompt\":\"a\",\"system_prompt\":\"b\"}"),
            true, &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("system_prompt", error.field);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_LENGTH,
        ykv_llm_test_apply_json(&current,
            "{\"system_prompt\":\"a\\u0001b\"}",
            strlen("{\"system_prompt\":\"a\\u0001b\"}"),
            true, &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("system_prompt", error.field);
    const char *good = "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, good, strlen(good), false,
                                &candidate, &error));
    const char *missing = "{\"base_url\":\"https://api.example.com/v1\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_INCOMPLETE,
        ykv_llm_test_apply_json(&current, missing, strlen(missing), false,
                                &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("model_id", error.field);
    /* Empty body is invalid JSON; a body over the JSON budget is TOO_LARGE. */
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&current, "", 0U, false, &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("body", error.field);
    char *oversized = (char *)malloc(YKV_LLM_TEST_JSON_MAX + 2U);
    TEST_ASSERT_NOT_NULL(oversized);
    if (oversized != NULL) {
        oversized[0] = '{';
        memset(oversized + 1U, ' ', YKV_LLM_TEST_JSON_MAX);
        oversized[YKV_LLM_TEST_JSON_MAX + 1U] = '\0';
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_TOO_LARGE,
            ykv_llm_test_apply_json(&current, oversized,
                                    YKV_LLM_TEST_JSON_MAX + 1U, false,
                                    &candidate, &error));
        TEST_ASSERT_EQUAL_STRING("body", error.field);
    }
    free(oversized);
    (void)base;
    ykv_llm_test_wipe(&candidate);
    ykv_llm_test_wipe(&current);
}

static void test_parse_prompt(void)
{
    const char *good = "{\"input\":\"Merhaba \\\"d\\u00fcnya\\\"\"}";
    char output[64];
    TEST_ASSERT_TRUE(ykv_llm_test_parse_prompt(good, strlen(good), output,
                                               sizeof(output)));
    TEST_ASSERT_EQUAL_STRING("Merhaba \"dünya\"", output);
    const char *bad[] = {
        "{}", "{\"input\":\"\"}", "{\"input\":\"x\",\"extra\":1}",
        "{\"input\":1}", "not json",
    };
    for (size_t i = 0U; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(bad[i], strlen(bad[i]), output,
                                                    sizeof(output)));
    }
    /* A full LLM answer (>1000 chars) is accepted by both parsers; the output
     * buffer is the only bound. */
    const size_t long_length = 9000U;
    const char prefix[] = "{\"input\":\"";
    const size_t prefix_len = sizeof(prefix) - 1U;
    char *long_body = (char *)malloc(long_length + prefix_len + 4U);
    char *long_output = (char *)malloc(long_length + 1U);
    TEST_ASSERT_NOT_NULL(long_body);
    TEST_ASSERT_NOT_NULL(long_output);
    if (long_body != NULL && long_output != NULL) {
        memcpy(long_body, prefix, prefix_len);
        memset(long_body + prefix_len, 'a', long_length);
        memcpy(long_body + prefix_len + long_length, "\"}", 2U);
        const size_t body_len = prefix_len + long_length + 2U;
        TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(long_body, body_len,
                                                    long_output, long_length));
        TEST_ASSERT_TRUE(ykv_llm_test_parse_prompt(long_body, body_len,
                                                   long_output, long_length + 1U));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length,
                                 (uint32_t)strlen(long_output));
        TEST_ASSERT_TRUE(ykv_tts_test_parse_prompt(long_body, body_len,
                                                   long_output, long_length + 1U));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length,
                                 (uint32_t)strlen(long_output));
    }
    free(long_output);
    free(long_body);

    /* 1500 chars accepted by both, matching the panel prompt path. */
    char long_body_1500[1600];
    char long_output_1501[1501];
    memcpy(long_body_1500, prefix, prefix_len);
    memset(long_body_1500 + prefix_len, 'a', 1500U);
    memcpy(long_body_1500 + prefix_len + 1500U, "\"}", 2U);
    const size_t pos1500 = prefix_len + 1500U + 2U;
    TEST_ASSERT_TRUE(ykv_llm_test_parse_prompt(long_body_1500, pos1500,
                                               long_output_1501, sizeof(long_output_1501)));
    TEST_ASSERT_EQUAL_UINT(1500U, (unsigned)strlen(long_output_1501));
    TEST_ASSERT_TRUE(ykv_tts_test_parse_prompt(long_body_1500, pos1500,
                                               long_output_1501, sizeof(long_output_1501)));
    TEST_ASSERT_EQUAL_UINT(1500U, (unsigned)strlen(long_output_1501));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults_and_apply_public_json);
    RUN_TEST(test_system_prompt_setter_and_validation);
    RUN_TEST(test_rejections);
    RUN_TEST(test_parse_prompt);
    return UNITY_END();
}

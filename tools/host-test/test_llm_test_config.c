/* HOST-UNIT evidence only for LLM test-panel config JSON validation and the
 * secret-free public view. No device NVS or upstream I/O is exercised. */
#include "llm_test_config.h"
#include "json_protocol.h"
#include "unity.h"
#include "alloc_budget.h"

#include <stdio.h>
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
    TEST_ASSERT_EQUAL_UINT16(100U, current.playback_gain_percent);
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
    /* Existing records without the local gain keep the unity default. */
    TEST_ASSERT_EQUAL_UINT16(100U, tts.playback_gain_percent);
    char *tts_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&tts, tts_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NULL(strstr(tts_public, "tts-canary-7"));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"voice_id\":\"alloy\""));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"playback_gain_percent\":100"));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"Authorization\""));
    free(tts_public);

    /* Voice HAT playback gain is a bounded integer percentage in the shared
     * test record; it round-trips through stored/public JSON and rejects
     * duplicates, wrong types, fractions and out-of-range values. */
    const char *gain_body = "{\"playback_gain_percent\":250}";
    ykv_llm_test_config_t tts_gain;
    ykv_llm_test_defaults(&tts_gain);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, gain_body, false, &tts_gain));
    TEST_ASSERT_EQUAL_UINT16(250U, tts_gain.playback_gain_percent);
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&tts_gain, false));
    char *gain_public = alloc_buffer(YKV_LLM_TEST_PUBLIC_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&tts_gain, gain_public,
                                              YKV_LLM_TEST_PUBLIC_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(gain_public, "\"playback_gain_percent\":250"));
    free(gain_public);
    char *gain_stored = alloc_buffer(YKV_LLM_TEST_JSON_MAX);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&tts_gain, gain_stored,
                                              YKV_LLM_TEST_JSON_MAX));
    TEST_ASSERT_NOT_NULL(strstr(gain_stored, "\"playback_gain_percent\":250"));
    ykv_llm_test_config_t gain_restored;
    ykv_llm_test_defaults(&gain_restored);
    ykv_config_input_error_t gain_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&gain_restored, gain_stored,
                                strlen(gain_stored), true, &gain_restored,
                                &gain_error));
    TEST_ASSERT_EQUAL_UINT16(250U, gain_restored.playback_gain_percent);
    ykv_llm_test_defaults(&tts_gain);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, "{}", false, &tts_gain));
    TEST_ASSERT_EQUAL_UINT16(100U, tts_gain.playback_gain_percent);
    static const char *const bad_gain[] = {
        "{\"playback_gain_percent\":49}",
        "{\"playback_gain_percent\":401}",
        "{\"playback_gain_percent\":-1}",
        "{\"playback_gain_percent\":100.5}",
        "{\"playback_gain_percent\":\"100\"}",
        "{\"playback_gain_percent\":true}",
        "{\"playback_gain_percent\":100,\"playback_gain_percent\":200}",
    };
    for (size_t i = 0U; i < sizeof(bad_gain) / sizeof(bad_gain[0]); ++i) {
        ykv_llm_test_defaults(&tts_gain);
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
            ykv_llm_test_apply_json(&tts, bad_gain[i], strlen(bad_gain[i]),
                                    false, &tts_gain, &gain_error));
        TEST_ASSERT_EQUAL_STRING("playback_gain_percent", gain_error.field);
        TEST_ASSERT_EQUAL_UINT16(100U, tts_gain.playback_gain_percent);
    }
    ykv_llm_test_defaults(&gain_restored);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, "{\"playback_gain_percent\":400}",
                                   false, &gain_restored));
    TEST_ASSERT_EQUAL_UINT16(400U, gain_restored.playback_gain_percent);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, "{\"playback_gain_percent\":50}",
                                   false, &gain_restored));
    TEST_ASSERT_EQUAL_UINT16(50U, gain_restored.playback_gain_percent);
    free(gain_stored);
    (void)tts_gain;
    (void)gain_restored;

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

    /* Timeout has no panel-specific 120 s ceiling: any positive integer
     * representable by the 16-bit seconds field is accepted by both the panel
     * POST path and stored-record parsing. */
    static const uint16_t accepted_timeouts[] = {1U, 120U, 121U, 600U, 65535U};
    for (size_t i = 0U; i < sizeof(accepted_timeouts) / sizeof(accepted_timeouts[0]); ++i) {
        char timeout_body[40];
        (void)snprintf(timeout_body, sizeof(timeout_body),
                       "{\"timeout_s\":%u}", (unsigned)accepted_timeouts[i]);
        ykv_llm_test_config_t long_tts;
        ykv_llm_test_defaults(&long_tts);
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
            apply_ok(&tts, timeout_body, false, &long_tts));
        TEST_ASSERT_EQUAL_UINT16(accepted_timeouts[i], long_tts.timeout_s);
        TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&long_tts, false));
        ykv_llm_test_wipe(&long_tts);
    }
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
    ykv_llm_test_wipe(&historical);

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
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":-1}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":1.5}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":65536}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":\"30\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":299}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":2001}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":600.5}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"silence_ms\":\"600\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"stream\",\"type\":\"string\",\"value\":\"x\"}]}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"extras\":["
        "{\"name\":\"sample_rate\",\"type\":\"number\",\"value\":\"16000\"}]}",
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
    /* Trailing JSON whitespace is accepted; trailing garbage, an embedded NUL
     * after the object, and a duplicate top-level field are rejected. */
    const char *good_tail =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"} \t\r\n";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, good_tail, strlen(good_tail), false,
                                &candidate, &error));
    const char *garbage_tail =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}x";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&current, garbage_tail, strlen(garbage_tail),
                                false, &candidate, &error));
    TEST_ASSERT_NULL(error.field);
    const char nul_tail[] =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}\0 ";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&current, nul_tail, sizeof(nul_tail) - 1U,
                                false, &candidate, &error));
    TEST_ASSERT_NULL(error.field);
    /* Embedded NUL inside a JSON string value or body is rejected. */
    const char nul_inside[] =
        "{\"system_prompt\":\"a\0b\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&current, nul_inside, sizeof(nul_inside) - 1U,
                                false, &candidate, &error));
    TEST_ASSERT_NULL(error.field);
    /* A body that holds an object with a literal NUL before its closing brace
     * cannot smuggle a prompt past the length-bounded parse. */
    const char nul_gap[] =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}\0"
        "{\"system_prompt\":\"sneak\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&current, nul_gap, sizeof(nul_gap) - 1U,
                                false, &candidate, &error));
    TEST_ASSERT_NULL(error.field);

    const char *dup_url =
        "{\"base_url\":\"https://api.example.com/v1\","
        "\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_UNKNOWN_FIELD,
        ykv_llm_test_apply_json(&current, dup_url, strlen(dup_url), false,
                                &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("base_url", error.field);
    const char *dup_schema =
        "{\"schema\":1,\"schema\":1,\"base_url\":\"https://api.example.com/v1\","
        "\"model_id\":\"m\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_UNKNOWN_FIELD,
        ykv_llm_test_apply_json(&current, dup_schema, strlen(dup_schema), false,
                                &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("schema", error.field);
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
        "{\"input\":1}", "not json", "{\"input\":\"x\"}garbage",
        "{\"input\":\"x\",\"input\":\"y\"}",
    };
    for (size_t i = 0U; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(bad[i], strlen(bad[i]), output,
                                                    sizeof(output)));
    }
    /* Trailing JSON whitespace is accepted; an embedded NUL after the object
     * (not a C-string terminator for this length-based parser) is rejected. */
    const char whitespace_tail[] = "{\"input\":\"x\"} \t\r\n";
    TEST_ASSERT_TRUE(ykv_llm_test_parse_prompt(whitespace_tail,
                                               sizeof(whitespace_tail) - 1U,
                                               output, sizeof(output)));
    TEST_ASSERT_EQUAL_STRING("x", output);
    const char nul_tail[] = "{\"input\":\"x\"}\0 ";
    TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(nul_tail, sizeof(nul_tail) - 1U,
                                                output, sizeof(output)));
    const char nul_inside[] = "{\"input\":\"a\0b\"}";
    TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(nul_inside,
                                                sizeof(nul_inside) - 1U,
                                                output, sizeof(output)));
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

/* Reproduce the board's limited largest-free-block pressure on the host: a
 * 17.5 KiB prompt previously returned 400 {"error":"memory"} at ~17.5k chars.
 * The board reports 110,592 bytes largest free; the 18,606-character save,
 * GET/public JSON, stored JSON and request writer must stay well below that
 * with no redundant prompt/config copies or cJSON print growth. */
static void make_backup_test_config(ykv_llm_test_config_t *config,
                                    const char *model,
                                    const char *voice,
                                    const char *language,
                                    const char *auth)
{
    ykv_llm_test_defaults(config);
    (void)snprintf(config->base_url, sizeof(config->base_url),
                   "http://192.168.2.10:2099/v1");
    (void)snprintf(config->model_id, sizeof(config->model_id), "%s", model);
    if (voice != NULL) {
        (void)snprintf(config->voice_id, sizeof(config->voice_id), "%s", voice);
    }
    if (language != NULL) {
        (void)snprintf(config->language, sizeof(config->language), "%s",
                       language);
    }
    config->timeout_s = 300U;
    config->header_count = 1U;
    (void)snprintf(config->headers[0].name, sizeof(config->headers[0].name),
                   "Authorization");
    (void)snprintf(config->headers[0].value, sizeof(config->headers[0].value),
                   "Bearer %s", auth);
    config->extra_count = 1U;
    (void)snprintf(config->extras[0].name, sizeof(config->extras[0].name),
                   "user");
    (void)snprintf(config->extras[0].value, sizeof(config->extras[0].value),
                   "yankivo/esp32/main");
    config->extras[0].type = YKV_LLM_TEST_EXTRA_STRING;
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(config, true));
}

static void test_backup_document_roundtrip_and_nulls(void)
{
    ykv_llm_test_config_t llm, tts, stt, decoded;
    make_backup_test_config(&llm, "openclaw/main", NULL, NULL, "llm-backup-canary");
    const char *prompt = "Sistem istemi: T\u00fcrk\u00e7e yan\u0131t ver.\nSat\u0131r 2 \"t\u0131rnak\" \\ ters";
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&llm, prompt));
    make_backup_test_config(&tts, "speaches-ai/piper-tr_TR-dfki-medium", "dfki",
                            NULL, "tts-backup-canary");
    make_backup_test_config(&stt, "Systran/faster-whisper-small", NULL, "tr",
                            "stt-backup-canary");
    stt.silence_ms = 450U;
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&tts, true));
    TEST_ASSERT_TRUE(ykv_stt_test_config_valid(&stt, true));

    const char *appcfg =
        "{\"schema\":4,\"wifi\":{\"ssid\":\"corpse\",\"password\":\"wifi-backup-canary\","
        "\"device_name\":\"yankivo\",\"allow_insecure_http\":false}}";
    char llm_json[YKV_LLM_TEST_JSON_MAX];
    char tts_json[YKV_LLM_TEST_JSON_MAX];
    char stt_json[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&llm, llm_json, sizeof(llm_json)));
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&tts, tts_json, sizeof(tts_json)));
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&stt, stt_json, sizeof(stt_json)));

    const ykv_backup_parts_t parts = {
        .appcfg_json = appcfg,
        .appcfg_length = strlen(appcfg),
        .llmtest_json = llm_json,
        .llmtest_length = strlen(llm_json),
        .ttstest_json = tts_json,
        .ttstest_length = strlen(tts_json),
        .stttest_json = stt_json,
        .stttest_length = strlen(stt_json),
    };
    const size_t size = ykv_backup_json_size(&parts);
    TEST_ASSERT_TRUE(size > 0U && size <= YKV_BACKUP_JSON_MAX);
    char *document = alloc_buffer(size);
    TEST_ASSERT_TRUE(ykv_backup_json(&parts, document, size));
    TEST_ASSERT_EQUAL_UINT32(size, (uint32_t)strlen(document) + 1U);
    TEST_ASSERT_FALSE(ykv_backup_json(&parts, document, size - 1U));
    TEST_ASSERT_TRUE(ykv_backup_json(&parts, document, size));

    /* The combined file is plaintext by design: Wi-Fi password, header values,
     * extras and prompts from all records are present. */
    TEST_ASSERT_NOT_NULL(strstr(document, "\"schema\":4"));
    TEST_ASSERT_NOT_NULL(strstr(document, "wifi-backup-canary"));
    TEST_ASSERT_NOT_NULL(strstr(document, "llm-backup-canary"));
    TEST_ASSERT_NOT_NULL(strstr(document, "tts-backup-canary"));
    TEST_ASSERT_NOT_NULL(strstr(document, "stt-backup-canary"));
    TEST_ASSERT_NOT_NULL(strstr(document, "yankivo/esp32/main"));
    TEST_ASSERT_NOT_NULL(strstr(document, "dfki"));
    TEST_ASSERT_NOT_NULL(strstr(document, "Systran/faster-whisper-small"));
    /* The prompt is JSON-escaped in the document and decoded by the record
     * parser below; its exact text is verified on the restored record. */
    TEST_ASSERT_NOT_NULL(strstr(document, "Sistem istemi:"));

    ykv_backup_document_t split;
    ykv_config_input_error_t error = {0};
    TEST_ASSERT_TRUE(ykv_backup_parse_json(document, strlen(document), &split,
                                           &error));
    /* Slices point into the original body and are exact. */
    TEST_ASSERT_TRUE(split.appcfg > document &&
                     split.appcfg + split.appcfg_length <= document + strlen(document));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)strlen(appcfg),
                             (uint32_t)split.appcfg_length);
    TEST_ASSERT_EQUAL_STRING_LEN(appcfg, split.appcfg, split.appcfg_length);
    TEST_ASSERT_EQUAL_STRING_LEN(llm_json, split.llmtest, split.llmtest_length);
    TEST_ASSERT_EQUAL_STRING_LEN(tts_json, split.ttstest, split.ttstest_length);
    TEST_ASSERT_EQUAL_STRING_LEN(stt_json, split.stttest, split.stttest_length);

    /* Restore each record through its existing validator with the shared
     * clear-text record parse path (same authoritative validator). */
    ykv_llm_test_defaults(&decoded);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&decoded, split.llmtest,
                                       split.llmtest_length, true, &decoded,
                                       &error));
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&decoded, true));
    TEST_ASSERT_EQUAL_STRING("openclaw/main", decoded.model_id);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-backup-canary",
                             decoded.headers[0].value);
    TEST_ASSERT_EQUAL_STRING("yankivo/esp32/main", decoded.extras[0].value);
    TEST_ASSERT_EQUAL_STRING(prompt, decoded.system_prompt);
    TEST_ASSERT_EQUAL_UINT16(300U, decoded.timeout_s);
    ykv_llm_test_wipe(&decoded);
    ykv_llm_test_defaults(&decoded);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&decoded, split.ttstest,
                                       split.ttstest_length, true, &decoded,
                                       &error));
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&decoded, true));
    TEST_ASSERT_EQUAL_STRING("dfki", decoded.voice_id);
    TEST_ASSERT_EQUAL_STRING("Bearer tts-backup-canary",
                             decoded.headers[0].value);
    ykv_llm_test_wipe(&decoded);
    ykv_llm_test_defaults(&decoded);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&decoded, split.stttest,
                                       split.stttest_length, true, &decoded,
                                       &error));
    TEST_ASSERT_TRUE(ykv_stt_test_config_valid(&decoded, true));
    TEST_ASSERT_EQUAL_STRING("Systran/faster-whisper-small", decoded.model_id);
    TEST_ASSERT_EQUAL_STRING("tr", decoded.language);
    TEST_ASSERT_EQUAL_UINT16(450U, decoded.silence_ms);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-backup-canary",
                             decoded.headers[0].value);
    ykv_llm_test_wipe(&decoded);
    free(document);

    /* Absent test records serialize as JSON null and parse back as length 0. */
    const ykv_backup_parts_t sparse = {
        .appcfg_json = appcfg,
        .appcfg_length = strlen(appcfg),
        .llmtest_json = llm_json,
        .llmtest_length = strlen(llm_json),
    };
    const size_t sparse_size = ykv_backup_json_size(&sparse);
    TEST_ASSERT_TRUE(sparse_size > 0U);
    char *sparse_doc = alloc_buffer(sparse_size);
    TEST_ASSERT_TRUE(ykv_backup_json(&sparse, sparse_doc, sparse_size));
    TEST_ASSERT_NOT_NULL(strstr(sparse_doc, "\"ttstest\":null"));
    TEST_ASSERT_NOT_NULL(strstr(sparse_doc, "\"stttest\":null"));
    TEST_ASSERT_TRUE(ykv_backup_parse_json(sparse_doc, strlen(sparse_doc),
                                           &split, &error));
    TEST_ASSERT_TRUE(split.llmtest_length > 0U);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)split.ttstest_length);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)split.stttest_length);
    TEST_ASSERT_NULL(split.ttstest);
    TEST_ASSERT_NULL(split.stttest);
    free(sparse_doc);
    /* A non-NUL-terminated slice still serializes/validates correctly. */
    char small = 'x';
    const ykv_backup_parts_t zero = {
        .appcfg_json = &small,
        .appcfg_length = 0U,
    };
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ykv_backup_json_size(&zero));
    ykv_llm_test_wipe(&llm);
    ykv_llm_test_wipe(&tts);
    ykv_llm_test_wipe(&stt);
}

static void test_backup_outer_parser_strictness(void)
{
    ykv_backup_document_t document;
    ykv_config_input_error_t error = {0};
    const char *valid =
        "{\"schema\":4,\"appcfg\":{\"schema\":4},"
        "\"llmtest\":{\"a\":\"}\"}, \"ttstest\": null,"
        "\"stttest\":null}";
    TEST_ASSERT_TRUE(ykv_backup_parse_json(valid, strlen(valid), &document,
                                           &error));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)document.ttstest_length);

    static const char *const rejected[] = {
        "", "[]", "null", "{}", "{\"schema\":4}", "{\"schema\":4,\"appcfg\":{}}",
        /* Duplicate and unknown outer members. */
        "{\"schema\":4,\"schema\":4,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null,\"extra\":1}",
        /* Wrong types for the outer schema/appcfg/test records. */
        "{\"schema\":\"4\",\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4.0,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":5,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":[],\"llmtest\":null,\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":[],\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":1,\"ttstest\":null,\"stttest\":null}",
        /* Malformed JSON, trailing data and unterminated strings. */
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":null} x",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":null,\"ttstest\":null,\"stttest\":\"}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":{\"x\":1,},\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":{\"x\":01},\"ttstest\":null,\"stttest\":null}",
        "{\"schema\":4,\"appcfg\":{},\"llmtest\":{\"x\":},\"ttstest\":null,\"stttest\":null}",
    };
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        TEST_ASSERT_FALSE_MESSAGE(
            ykv_backup_parse_json(rejected[i], strlen(rejected[i]),
                                  &document, &error), rejected[i]);
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK, error.status);
    }
    /* Embedded NUL, empty body, and oversize input are rejected with status. */
    const char embedded[] = "{\"schema\":4,\0\"appcfg\":{}}";
    TEST_ASSERT_FALSE(ykv_backup_parse_json(embedded, sizeof(embedded) - 1U,
                                            &document, &error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON, error.status);
    TEST_ASSERT_FALSE(ykv_backup_parse_json("", 0U, &document, &error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON, error.status);
    char *huge = (char *)malloc(YKV_BACKUP_JSON_MAX + 1U);
    TEST_ASSERT_NOT_NULL(huge);
    if (huge != NULL) {
        memset(huge, ' ', YKV_BACKUP_JSON_MAX + 1U);
        TEST_ASSERT_FALSE(ykv_backup_parse_json(huge, YKV_BACKUP_JSON_MAX + 1U,
                                                &document, &error));
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_TOO_LARGE, error.status);
        free(huge);
    }
    /* Duplicate escaped/general keys are recognized after JSON unescaping. */
    const char *escaped_dup =
        "{\"sche\\u006da\":4,\"schema\":4,\"appcfg\":{},\"llmtest\":null,"
        "\"ttstest\":null,\"stttest\":null}";
    TEST_ASSERT_FALSE(ykv_backup_parse_json(escaped_dup, strlen(escaped_dup),
                                            &document, &error));
    /* Nested strings with braces and escapes do not confuse the scanner. */
    const char *nested =
        "{\"schema\":4,\"appcfg\":{\"wifi\":{\"password\":\"a\\\"}\\\\b\"}},"
        "\"llmtest\":{\"system_prompt\":\"line1\\nline2\\u00e7\"},"
        "\"ttstest\":null,\"stttest\":null}";
    TEST_ASSERT_TRUE_MESSAGE(ykv_backup_parse_json(nested, strlen(nested),
                                                   &document, &error),
                             nested);
    /* Inner slices are validated by each reader's own parser, not here: an
     * outer-syntax-valid but inner-invalid record still parses into a slice. */
    const char *inner_bad =
        "{\"schema\":4,\"appcfg\":{\"bogus\":1},\"llmtest\":{\"schema\":9},"
        "\"ttstest\":null,\"stttest\":null}";
    TEST_ASSERT_TRUE(ykv_backup_parse_json(inner_bad, strlen(inner_bad),
                                           &document, &error));
    ykv_llm_test_config_t config;
    ykv_llm_test_defaults(&config);
    TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_stored_json(&config, document.llmtest,
                                       document.llmtest_length, true, &config,
                                       &error));
    ykv_llm_test_wipe(&config);
}

static void test_long_prompt_allocation_budget(void)
{
    const size_t prompt_length = 18606U;
    const size_t prefix_length = sizeof("{\"system_prompt\":\"") - 1U;
    char *prompt = (char *)malloc(prompt_length + 1U);
    char *body = (char *)malloc(prompt_length + 32U);
    TEST_ASSERT_NOT_NULL(prompt);
    TEST_ASSERT_NOT_NULL(body);
    memset(prompt, 'p', prompt_length);
    prompt[prompt_length] = '\0';
    memcpy(body, "{\"system_prompt\":\"", prefix_length);
    memcpy(body + prefix_length, prompt, prompt_length);
    memcpy(body + prefix_length + prompt_length, "\"}", 2U);
    const size_t body_length = prefix_length + prompt_length + 2U;

    ykv_llm_test_config_t current;
    ykv_llm_test_config_t candidate;
    ykv_llm_test_defaults(&current);
    ykv_llm_test_defaults(&candidate);
    const char *base =
        "{\"base_url\":\"http://192.168.2.10:18789/v1\","
        "\"model_id\":\"openclaw/main\",\"headers\":"
        "[{\"name\":\"Authorization\",\"value\":\"Bearer budget-canary\"}],"
        "\"extras\":[{\"name\":\"user\",\"type\":\"string\","
        "\"value\":\"yankivo/esp32/main\"}]}";
    ykv_config_input_error_t error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, base, strlen(base), false, &current,
                                &error));
    /* Model the live regression: the device already holds a 17,400-character
     * stored prompt while saving the 18,606-character replacement. */
    const size_t prior_prompt_length = 17400U;
    char *prior_prompt = (char *)malloc(prior_prompt_length + 1U);
    TEST_ASSERT_NOT_NULL(prior_prompt);
    memset(prior_prompt, 'o', prior_prompt_length);
    prior_prompt[prior_prompt_length] = '\0';
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&current, prior_prompt));

    /* Charge the panel's resident objects: current+candidate config structs,
     * the POST body buffer, and the existing 17,400-byte prompt. apply_json
     * additionally allocates its scratch struct, parsed cJSON tree and the
     * transferred new 18,606-byte prompt, all inside the same 110,592-byte
     * largest-free-block ceiling. The probe buffers stay charged but are not
     * written, so the transfer's byte-identity can still be checked below. */
    ykv_alloc_budget_begin(110592U);
    void *panel_structs_probe = malloc(2U * sizeof(ykv_llm_test_config_t));
    void *panel_body_probe = malloc(body_length + 1U);
    void *panel_prior_prompt_probe = malloc(prior_prompt_length + 1U);
    TEST_ASSERT_NOT_NULL(panel_structs_probe);
    TEST_ASSERT_NOT_NULL(panel_body_probe);
    TEST_ASSERT_NOT_NULL(panel_prior_prompt_probe);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, body, body_length, false, &candidate,
                                &error));
    ykv_alloc_budget_end();
    free(panel_prior_prompt_probe);
    free(panel_body_probe);
    free(panel_structs_probe);
    free(prior_prompt);
    /* The legacy path peaked with two prompt copies + two structs + the
     * parsed tree + cJSON print growth; after the refactor the same save
     * finishes below the 110,592-byte largest-free-block ceiling. */
    TEST_ASSERT_TRUE(ykv_alloc_budget_peak() >
                     2U * sizeof(ykv_llm_test_config_t));
    TEST_ASSERT_TRUE(ykv_alloc_budget_peak() < 110592U);
    TEST_ASSERT_TRUE(ykv_alloc_budget_live() <= ykv_alloc_budget_peak());
    TEST_ASSERT_EQUAL_UINT32((uint32_t)prompt_length,
                             (uint32_t)candidate.system_prompt_length);
    TEST_ASSERT_EQUAL_STRING(prompt, candidate.system_prompt);

    /* The saved Authorization secret survives a long system-prompt save. */
    TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)candidate.header_count);
    TEST_ASSERT_EQUAL_STRING("Bearer budget-canary",
                             candidate.headers[0].value);

    /* Public GET JSON and stored JSON serialize without a growing cJSON
     * print buffer; exact sizes include one trailing NUL. */
    /* GET holds the config struct, then allocates the dynamic JSON response. */
    ykv_alloc_budget_begin(110592U);
    void *get_config_probe = malloc(sizeof(ykv_llm_test_config_t));
    TEST_ASSERT_NOT_NULL(get_config_probe);
    const size_t public_size = ykv_llm_test_json_size(&candidate, true);
    TEST_ASSERT_TRUE(public_size > prompt_length &&
                     public_size <= YKV_LLM_TEST_PUBLIC_JSON_MAX);
    char *public_json = (char *)malloc(public_size);
    TEST_ASSERT_NOT_NULL(public_json);
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&candidate, public_json,
                                              public_size));
    ykv_alloc_budget_end();
    free(get_config_probe);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(public_size - 1U),
                             (uint32_t)strlen(public_json));
    TEST_ASSERT_NOT_NULL(strstr(public_json, prompt));
    TEST_ASSERT_NULL(strstr(public_json, "budget-canary"));
    free(public_json);

    ykv_alloc_budget_begin(110592U);
    const size_t stored_size = ykv_llm_test_json_size(&candidate, false);
    TEST_ASSERT_TRUE(stored_size > 0U && stored_size <= YKV_LLM_TEST_JSON_MAX);
    char *stored_json = (char *)malloc(stored_size);
    TEST_ASSERT_NOT_NULL(stored_json);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&candidate, stored_json,
                                              stored_size));
    ykv_alloc_budget_end();
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(stored_size - 1U),
                             (uint32_t)strlen(stored_json));
    TEST_ASSERT_NOT_NULL(strstr(stored_json, prompt));

    /* Outgoing LLM request body for a long saved prompt, sized without a cJSON
     * tree or geometric print buffer. */
    /* The request path holds the loaded config and the outgoing body; prompt
     * parsing/answer buffers are outside this top-level panel request test. */
    ykv_alloc_budget_begin(110592U);
    void *request_config_probe = malloc(sizeof(ykv_llm_test_config_t));
    TEST_ASSERT_NOT_NULL(request_config_probe);
    const size_t request_size = ykv_json_llm_request_size(
        "openclaw/main", candidate.system_prompt, "Merhaba", candidate.extras,
        candidate.extra_count);
    TEST_ASSERT_TRUE(request_size > prompt_length);
    char *request = (char *)malloc(request_size);
    TEST_ASSERT_NOT_NULL(request);
    const size_t request_n = ykv_json_write_llm_request(
        "openclaw/main", candidate.system_prompt, "Merhaba", candidate.extras,
        candidate.extra_count, request, request_size);
    ykv_alloc_budget_end();
    free(request_config_probe);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(request_size - 1U),
                             (uint32_t)request_n);
    TEST_ASSERT_NOT_NULL(strstr(request, prompt));
    TEST_ASSERT_NOT_NULL(strstr(request,
        "\"role\":\"user\",\"content\":\"Merhaba\""));
    TEST_ASSERT_NOT_NULL(strstr(request, "\"user\":\"yankivo/esp32/main\""));
    free(request);

    /* Outgoing TTS request body for a long saved answer, same allocation-free
     * writer with extras and exact capacity. */
    ykv_alloc_budget_begin(110592U);
    const size_t tts_size = ykv_json_tts_request_size(
        "tts-1", "alloy", candidate.system_prompt, 105U, candidate.extras,
        candidate.extra_count);
    TEST_ASSERT_TRUE(tts_size > prompt_length);
    char *tts_request = (char *)malloc(tts_size);
    TEST_ASSERT_NOT_NULL(tts_request);
    const size_t tts_n = ykv_json_write_tts_request(
        "tts-1", "alloy", candidate.system_prompt, 105U, candidate.extras,
        candidate.extra_count, tts_request, tts_size);
    ykv_alloc_budget_end();
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(tts_size - 1U), (uint32_t)tts_n);
    TEST_ASSERT_NOT_NULL(strstr(tts_request, prompt));
    TEST_ASSERT_NOT_NULL(strstr(tts_request,
        "\"response_format\":\"pcm\",\"stream\":true,\"sample_rate\":24000,"
        "\"speed\":1.05"));
    TEST_ASSERT_NOT_NULL(strstr(tts_request, "\"user\":\"yankivo/esp32/main\""));
    free(tts_request);
    free(stored_json);

    /* Prompt parsed out of a POST request body without copying the input to a
     * second buffer or cJSON tree string. */
    char *input_body = (char *)malloc(prompt_length + 32U);
    char *decoded = (char *)malloc(prompt_length + 1U);
    TEST_ASSERT_NOT_NULL(input_body);
    TEST_ASSERT_NOT_NULL(decoded);
    memcpy(input_body, "{\"input\":\"", 10U);
    memcpy(input_body + 10U, prompt, prompt_length);
    memcpy(input_body + 10U + prompt_length, "\"}", 2U);
    /* The panel request holds the config struct, decoded prompt, and answer
     * buffer (16 KiB) while parsing/calling upstream. Charging those buffers
     * here stays inside the same 110,592-byte largest-free-block model. */
    ykv_alloc_budget_begin(110592U);
    void *request_struct_probe = malloc(sizeof(ykv_llm_test_config_t));
    void *request_body_probe = malloc(10U + prompt_length + 2U + 1U);
    char *request_answer_probe = (char *)malloc(16U * 1024U + 1U);
    TEST_ASSERT_NOT_NULL(request_struct_probe);
    TEST_ASSERT_NOT_NULL(request_body_probe);
    TEST_ASSERT_NOT_NULL(request_answer_probe);
    TEST_ASSERT_TRUE(ykv_llm_test_parse_prompt(input_body,
                                               10U + prompt_length + 2U,
                                               decoded, prompt_length + 1U));
    const size_t long_request_size = ykv_json_llm_request_size(
        "openclaw/main", decoded, "Merhaba", candidate.extras,
        candidate.extra_count);
    char *long_request = (char *)malloc(long_request_size);
    TEST_ASSERT_NOT_NULL(long_request);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(long_request_size - 1U),
        (uint32_t)ykv_json_write_llm_request(
            "openclaw/main", decoded, "Merhaba", candidate.extras,
            candidate.extra_count, long_request, long_request_size));
    ykv_alloc_budget_end();
    free(long_request);
    free(request_answer_probe);
    free(request_body_probe);
    free(request_struct_probe);
    TEST_ASSERT_EQUAL_STRING(prompt, decoded);
    free(decoded);
    free(input_body);

    ykv_llm_test_wipe(&candidate);
    ykv_llm_test_wipe(&current);
    free(body);
    free(prompt);
}

/* Malformed, duplicate-key and escaped long-prompt bodies stay inside the same
 * allocation budget and leave the previous candidate intact on rejection. */
static void test_alloc_budget_malformed_and_escaped(void)
{
    /* Escaped/UTF-8 content still has no character cap; keep the raw prompt
     * inside the 24 KiB JSON ceiling once JSON escaping is applied. */
    /* Every quote/backslash/newline expands to two bytes in JSON, so keep the
     * raw text smaller to stay inside the 24 KiB config JSON ceiling. */
    const size_t escaped_raw = 7000U;
    char *raw = (char *)malloc(escaped_raw + 1U);
    char *escaped = (char *)malloc(escaped_raw * 2U + 1U);
    TEST_ASSERT_NOT_NULL(raw);
    TEST_ASSERT_NOT_NULL(escaped);
    size_t used = 0U;
    for (size_t i = 0U; i < escaped_raw; ++i) {
        const char c = (i % 4U == 0U) ? '"' : (i % 4U == 1U) ? '\\' :
                       (i % 4U == 2U) ? '\n' : 'T';
        raw[i] = c;
        if (c == '"' || c == '\\' || c == '\n') {
            escaped[used++] = '\\';
            escaped[used++] = (c == '\n') ? 'n' : c;
        } else {
            escaped[used++] = c;
        }
    }
    raw[escaped_raw] = '\0';
    escaped[used] = '\0';
    const size_t prefix_length = sizeof("{\"system_prompt\":\"") - 1U;
    char *body = (char *)malloc(prefix_length + used + 2U);
    TEST_ASSERT_NOT_NULL(body);
    memcpy(body, "{\"system_prompt\":\"", prefix_length);
    memcpy(body + prefix_length, escaped, used);
    memcpy(body + prefix_length + used, "\"}", 2U);
    const size_t body_length = prefix_length + used + 2U;
    TEST_ASSERT_TRUE(body_length <= YKV_LLM_TEST_JSON_MAX);

    ykv_llm_test_config_t current;
    ykv_llm_test_config_t candidate;
    ykv_llm_test_defaults(&current);
    ykv_llm_test_defaults(&candidate);
    const char *base =
        "{\"base_url\":\"http://192.168.2.10:18789/v1\","
        "\"model_id\":\"openclaw/main\",\"headers\":"
        "[{\"name\":\"Authorization\",\"value\":\"Bearer escaped-canary\"}]}";
    ykv_config_input_error_t error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, base, strlen(base), false, &current,
                                &error));
    ykv_alloc_budget_begin(110592U);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, body, body_length, false, &candidate,
                                &error));
    ykv_alloc_budget_end();
    TEST_ASSERT_TRUE(ykv_alloc_budget_peak() > 0U);
    TEST_ASSERT_EQUAL_STRING(raw, candidate.system_prompt);
    TEST_ASSERT_EQUAL_STRING("Bearer escaped-canary",
                             candidate.headers[0].value);

    /* The serialized stored/public/request views re-escape the same content
     * without another copy beyond the output buffer. */
    ykv_alloc_budget_begin(110592U);
    const size_t stored_size = ykv_llm_test_json_size(&candidate, false);
    TEST_ASSERT_TRUE(stored_size > used &&
                     stored_size <= YKV_LLM_TEST_JSON_MAX);
    char *stored = (char *)malloc(stored_size);
    TEST_ASSERT_NOT_NULL(stored);
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&candidate, stored, stored_size));
    ykv_alloc_budget_end();
    TEST_ASSERT_NOT_NULL(strstr(stored, escaped));
    free(stored);

    /* A missing/malformed end and a duplicate top-level key must fail inside
     * budget and restore the rejected candidate to the previous full prompt. */
    const size_t bad_prompt_length = 18606U;
    char *bad = (char *)malloc(bad_prompt_length + 32U);
    TEST_ASSERT_NOT_NULL(bad);
    memcpy(bad, "{\"system_prompt\":\"", prefix_length);
    memset(bad + prefix_length, 'p', bad_prompt_length);
    memcpy(bad + prefix_length + bad_prompt_length, "\"", 1U);
    ykv_llm_test_config_t rejected;
    ykv_llm_test_defaults(&rejected);
    ykv_alloc_budget_begin(110592U);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
        ykv_llm_test_apply_json(&candidate, bad,
                                prefix_length + bad_prompt_length + 1U, false,
                                &rejected, &error));
    ykv_alloc_budget_end();
    TEST_ASSERT_EQUAL_STRING(raw, rejected.system_prompt);
    TEST_ASSERT_EQUAL_STRING("Bearer escaped-canary",
                             rejected.headers[0].value);
    ykv_llm_test_defaults(&rejected);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_UNKNOWN_FIELD,
        ykv_llm_test_apply_json(&candidate,
                                "{\"system_prompt\":\"a\",\"system_prompt\":\"b\"}",
                                strlen("{\"system_prompt\":\"a\",\"system_prompt\":\"b\"}"),
                                false, &rejected, &error));
    TEST_ASSERT_EQUAL_STRING("system_prompt", error.field);
    TEST_ASSERT_EQUAL_STRING(raw, rejected.system_prompt);
    ykv_llm_test_wipe(&rejected);
    free(bad);

    /* Omitting system_prompt keeps the previous full prompt through a budgeted
     * merge and a rejected update leaves it intact. */
    ykv_alloc_budget_begin(110592U);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&candidate, "{\"timeout_s\":45}",
                                strlen("{\"timeout_s\":45}"), false, &candidate,
                                &error));
    ykv_alloc_budget_end();
    TEST_ASSERT_EQUAL_UINT16(45U, candidate.timeout_s);
    TEST_ASSERT_EQUAL_STRING(raw, candidate.system_prompt);

    ykv_llm_test_wipe(&candidate);
    ykv_llm_test_wipe(&current);
    free(body);
    free(escaped);
    free(raw);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults_and_apply_public_json);
    RUN_TEST(test_system_prompt_setter_and_validation);
    RUN_TEST(test_rejections);
    RUN_TEST(test_parse_prompt);
    RUN_TEST(test_backup_document_roundtrip_and_nulls);
    RUN_TEST(test_backup_outer_parser_strictness);
    RUN_TEST(test_long_prompt_allocation_budget);
    RUN_TEST(test_alloc_budget_malformed_and_escaped);
    return UNITY_END();
}

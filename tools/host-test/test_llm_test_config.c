/* HOST-UNIT evidence only for LLM test-panel config JSON validation and the
 * secret-free public view. No device NVS or upstream I/O is exercised. */
#include "llm_test_config.h"
#include "json_protocol.h"
#include "unity.h"

#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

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
    TEST_ASSERT_EQUAL_UINT16(120U, current.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(600U, current.silence_ms);
    TEST_ASSERT_EQUAL_UINT16(600U, ykv_llm_test_silence_ms(&current));
    TEST_ASSERT_EQUAL_STRING("tr", current.language);
    TEST_ASSERT_FALSE(ykv_llm_test_config_valid(&current, false));

    const char *body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"gpt-test\","
        "\"timeout_s\":45,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer llm-test-canary-9\"},"
        "{\"name\":\"X-Trace\",\"value\":\"trace-1\"}]}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, body, false, &candidate));
    TEST_ASSERT_EQUAL_STRING("https://api.example.com/v1", candidate.base_url);
    TEST_ASSERT_EQUAL_STRING("gpt-test", candidate.model_id);
    TEST_ASSERT_EQUAL_UINT16(45U, candidate.timeout_s);
    TEST_ASSERT_EQUAL_UINT32(2U, (uint32_t)candidate.header_count);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9",
                             candidate.headers[0].value);

    char public_json[YKV_LLM_TEST_PUBLIC_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&candidate, public_json,
                                              sizeof(public_json)));
    TEST_ASSERT_NULL(strstr(public_json, "canary"));
    TEST_ASSERT_NULL(strstr(public_json, "trace-1"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"Authorization\""));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"X-Trace\""));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"configured\":true"));

    char stored[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&candidate, stored, sizeof(stored)));
    TEST_ASSERT_NOT_NULL(strstr(stored, "llm-test-canary-9"));
    ykv_llm_test_config_t restored;
    ykv_llm_test_defaults(&restored);
    ykv_config_input_error_t error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&restored, stored, strlen(stored), true,
                                &restored, &error));
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9", restored.headers[0].value);

    /* Empty value retains the same saved header; omitting headers clears none
     * only if the array is omitted, while an empty array removes all headers. */
    const char *retain =
        "{\"headers\":[{\"name\":\"authorization\",\"value\":\"\"}]}";
    ykv_llm_test_config_t updated;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&candidate, retain, false, &updated));
    TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)updated.header_count);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-test-canary-9",
                             updated.headers[0].value);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&candidate, "{\"headers\":[]}", false, &updated));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)updated.header_count);

    /* HTTP base URL is accepted only when insecure HTTP is allowed. */
    const char *plain =
        "{\"base_url\":\"http://192.168.1.20:8080/v1\",\"model_id\":\"local\"}";
    ykv_config_input_error_t insecure_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL,
        ykv_llm_test_apply_json(&current, plain, strlen(plain), false,
                                &candidate, &insecure_error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL, insecure_error.status);
    TEST_ASSERT_EQUAL_STRING("base_url", insecure_error.field);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, plain, true, &candidate));

    /* TTS reuses the record but additionally requires a visible voice id. */
    TEST_ASSERT_FALSE(ykv_tts_test_config_valid(&candidate, true));
    const char *tts_body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"tts-1\","
        "\"voice_id\":\"alloy\",\"timeout_s\":30,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer tts-canary-7\"}]}";
    ykv_llm_test_config_t tts;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, tts_body, false, &tts));
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&tts, false));
    TEST_ASSERT_EQUAL_STRING("alloy", tts.voice_id);
    char tts_public[YKV_LLM_TEST_PUBLIC_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&tts, tts_public,
                                              sizeof(tts_public)));
    TEST_ASSERT_NULL(strstr(tts_public, "tts-canary-7"));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"voice_id\":\"alloy\""));
    TEST_ASSERT_NOT_NULL(strstr(tts_public, "\"Authorization\""));

    /* STT reuses the record with a visible language and hides secrets too. */
    const char *stt_body =
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"whisper-1\","
        "\"language\":\"en\",\"timeout_s\":90,\"silence_ms\":450,\"headers\":["
        "{\"name\":\"Authorization\",\"value\":\"Bearer stt-canary-3\"}]}";
    ykv_llm_test_config_t stt;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&current, stt_body, false, &stt));
    TEST_ASSERT_TRUE(ykv_stt_test_config_valid(&stt, false));
    TEST_ASSERT_EQUAL_STRING("en", stt.language);
    TEST_ASSERT_EQUAL_UINT16(450U, stt.silence_ms);
    TEST_ASSERT_EQUAL_UINT16(450U, ykv_llm_test_silence_ms(&stt));
    char stt_public[YKV_LLM_TEST_PUBLIC_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&stt, stt_public,
                                              sizeof(stt_public)));
    TEST_ASSERT_NULL(strstr(stt_public, "stt-canary-3"));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"language\":\"en\""));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"silence_ms\":450"));
    TEST_ASSERT_NOT_NULL(strstr(stt_public, "\"Authorization\""));
    char stt_stored[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&stt, stt_stored,
                                              sizeof(stt_stored)));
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
    char extras_public[YKV_LLM_TEST_PUBLIC_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&with_extras, extras_public,
                                              sizeof(extras_public)));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"name\":\"user\""));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"type\":\"number\""));
    TEST_ASSERT_NOT_NULL(strstr(extras_public, "\"value\":\"900\""));
    char extras_stored[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&with_extras, extras_stored,
                                              sizeof(extras_stored)));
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

    /* The maximum test-panel timeout is 600 s (long TTS synthesis). */
    ykv_llm_test_config_t long_tts;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&tts, "{\"timeout_s\":600}", false, &long_tts));
    TEST_ASSERT_EQUAL_UINT16(600U, long_tts.timeout_s);
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&long_tts, false));

    /* System prompt: optional, preserved when omitted, clearable, round-trips
     * through NVS encode/public JSON, and appears in the public view. */
    const char *system_body =
        "{\"system_prompt\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\\n"
        "Sat\u0131r 2\"}";
    ykv_llm_test_config_t with_system;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&tts, system_body, false, &with_system));
    TEST_ASSERT_EQUAL_STRING("K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\nSat\u0131r 2",
                             with_system.system_prompt);
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&with_system, false));
    char system_public[YKV_LLM_TEST_PUBLIC_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_public_json(&with_system, system_public,
                                              sizeof(system_public)));
    TEST_ASSERT_NOT_NULL(strstr(system_public, "\"system_prompt\":\"K\u0131sa ve T\u00fcrk\u00e7e yan\u0131t ver.\\nSat\u0131r 2\""));
    TEST_ASSERT_NULL(strstr(system_public, "llm-test-canary-9"));
    char system_stored[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&with_system, system_stored,
                                              sizeof(system_stored)));
    ykv_llm_test_config_t system_restored;
    ykv_llm_test_defaults(&system_restored);
    ykv_config_input_error_t system_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&system_restored, system_stored,
                                strlen(system_stored), true, &system_restored,
                                &system_error));
    TEST_ASSERT_EQUAL_STRING(with_system.system_prompt,
                             system_restored.system_prompt);
    /* Omitting system_prompt keeps it; an empty string clears it. */
    ykv_llm_test_config_t system_kept;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          apply_ok(&with_system, "{}", false, &system_kept));
    TEST_ASSERT_EQUAL_STRING(with_system.system_prompt,
                             system_kept.system_prompt);
    ykv_llm_test_config_t system_cleared;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        apply_ok(&with_system, "{\"system_prompt\":\"\"}", false, &system_cleared));
    TEST_ASSERT_EQUAL_STRING("", system_cleared.system_prompt);
    /* Maximum length is accepted; one byte over is rejected. */
    char system_max_body[YKV_LLM_TEST_SYSTEM_PROMPT_MAX + 32U];
    const size_t prefix_length = sizeof("{\"system_prompt\":\"") - 1U;
    memcpy(system_max_body, "{\"system_prompt\":\"", prefix_length);
    size_t max_pos = prefix_length;
    for (size_t i = 0U; i < YKV_LLM_TEST_SYSTEM_PROMPT_MAX; ++i) {
        system_max_body[max_pos++] = 's';
    }
    memcpy(system_max_body + max_pos, "\"}", 2U);
    max_pos += 2U;
    ykv_llm_test_config_t system_max;
    ykv_config_input_error_t max_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&tts, system_max_body, max_pos, false,
                                &system_max, &max_error));
    TEST_ASSERT_EQUAL_UINT32(YKV_LLM_TEST_SYSTEM_PROMPT_MAX,
                             (uint32_t)strlen(system_max.system_prompt));
    char system_too_long_body[YKV_LLM_TEST_SYSTEM_PROMPT_MAX + 32U];
    memcpy(system_too_long_body, "{\"system_prompt\":\"", prefix_length);
    size_t over_pos = prefix_length;
    for (size_t i = 0U; i <= YKV_LLM_TEST_SYSTEM_PROMPT_MAX; ++i) {
        system_too_long_body[over_pos++] = 's';
    }
    memcpy(system_too_long_body + over_pos, "\"}", 2U);
    over_pos += 2U;
    ykv_llm_test_config_t system_too_long;
    ykv_config_input_error_t long_error = {0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_LENGTH,
        ykv_llm_test_apply_json(&tts, system_too_long_body, over_pos,
                                false, &system_too_long, &long_error));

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
}

static void test_rejections(void)
{
    ykv_llm_test_config_t current;
    ykv_llm_test_config_t candidate;
    ykv_config_input_error_t error = {0};
    ykv_llm_test_defaults(&current);
    const char *base =
        "\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"";
    const char *bodies[] = {
        "{\"base_url\":\"https://api.example.com/v2\",\"model_id\":\"m\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"\"}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":0}",
        "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\",\"timeout_s\":601}",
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
    const char *good = "{\"base_url\":\"https://api.example.com/v1\",\"model_id\":\"m\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_llm_test_apply_json(&current, good, strlen(good), false,
                                &candidate, &error));
    const char *missing = "{\"base_url\":\"https://api.example.com/v1\"}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_INCOMPLETE,
        ykv_llm_test_apply_json(&current, missing, strlen(missing), false,
                                &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("model_id", error.field);
    (void)base;
}

static void test_parse_prompt(void)
{
    char output[YKV_LLM_TEST_PROMPT_MAX + 1U];
    const char *good = "{\"input\":\"Merhaba \\\"d\\u00fcnya\\\"\"}";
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
    /* A full LLM answer (>1000 chars) is accepted for the TTS panel. */
    char long_body[YKV_TTS_TEST_PROMPT_MAX + 32U];
    char long_output[YKV_TTS_TEST_PROMPT_MAX + 1U];
    const char prefix[] = "{\"input\":\"";
    memcpy(long_body, prefix, sizeof(prefix) - 1U);
    size_t pos = sizeof(prefix) - 1U;
    for (size_t i = 0U; i < 1500U; ++i) long_body[pos++] = 'a';
    memcpy(long_body + pos, "\"}", 2U);
    pos += 2U;
    TEST_ASSERT_FALSE(ykv_llm_test_parse_prompt(long_body, pos, long_output,
                                                sizeof(long_output)));
    TEST_ASSERT_TRUE(ykv_tts_test_parse_prompt(long_body, pos, long_output,
                                               sizeof(long_output)));
    TEST_ASSERT_EQUAL_UINT(1500U, (unsigned)strlen(long_output));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults_and_apply_public_json);
    RUN_TEST(test_rejections);
    RUN_TEST(test_parse_prompt);
    return UNITY_END();
}

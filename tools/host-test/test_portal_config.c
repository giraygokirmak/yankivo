/* HOST-UNIT development evidence only. No device flash, Wi-Fi, provider call,
 * microphone, playback or NVS power-cut test is implied by this file. */
#include "app_config.h"
#include "config_store.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void fill_complete(ykv_app_config_t *config)
{
    ykv_app_config_defaults(config);
    strcpy(config->network.ssid, "test-ssid");
    strcpy(config->network.password, "test-pass");
    strcpy(config->network.device_name, "yankivo-test");
    strcpy(config->stt.base_url, "http://stt.local/v1");
    strcpy(config->stt.model_id, "stt-model");
    strcpy(config->stt.authorization_value, "Bearer stt-canary-0001");
    strcpy(config->llm.base_url, "http://llm.local/v1");
    strcpy(config->llm.model_id, "llm-model");
    strcpy(config->llm.authorization_value, "Bearer llm-canary-0002");
    strcpy(config->tts.base_url, "http://tts.local/v1");
    strcpy(config->tts.model_id, "tts-model");
    strcpy(config->voice_id, "alloy");
    strcpy(config->tts.authorization_value, "Bearer tts-canary-0003");
    config->network.allow_insecure_http = true;
    config->complete = true;
}

static void test_url_contract(void)
{
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("https://api.example.com/v1", false));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("https://api.example.com:8443/v1", false));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("https://192.168.1.20/v1", false));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("https://stt.local/v1", false));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("http://stt.local/v1", false));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("http://stt.local/v1", true));
    TEST_ASSERT_TRUE(ykv_config_valid_base_url("http://192.168.2.10:2099/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("http://192.168.2.10:2099/v1/", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com/v1/", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com/v2", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("ftp://api.example.com/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://user@api.example.com/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com/v1?x=1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com/v1#x", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com/a/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com:0/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api.example.com:65536/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://999.1.1.1/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://api..example.com/v1", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url("https://API.example.com/v1\n", false));
    TEST_ASSERT_FALSE(ykv_config_valid_base_url(NULL, true));
}

static void test_endpoint_contract(void)
{
    ykv_service_config_t service;
    char output[APP_CONFIG_BASE_URL_MAX + 32U];
    memset(&service, 0, sizeof(service));
    strcpy(service.base_url, "http://llm.local/v1");
    TEST_ASSERT_TRUE(ykv_app_config_endpoint(&service, true, "/chat/completions",
                                             output, sizeof(output)));
    TEST_ASSERT_EQUAL_STRING("http://llm.local/v1/chat/completions", output);
    TEST_ASSERT_FALSE(ykv_app_config_endpoint(&service, true, "/audio/transcriptions/",
                                              output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_app_config_endpoint(&service, true, "/models",
                                              output, sizeof(output)));
    TEST_ASSERT_TRUE(ykv_app_config_endpoint(&service, false, "/chat/completions",
                                             output, sizeof(output)));
    TEST_ASSERT_EQUAL_STRING("http://llm.local/v1/chat/completions", output);
}

static void test_authorization_header(void)
{
    char value[APP_CONFIG_AUTH_VALUE_MAX + 1U];
    const char *valid = "Authorization: Bearer canary-token 42";
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
    static char long_value[APP_CONFIG_AUTH_VALUE_MAX + 128U];
    static char too_long[APP_CONFIG_AUTH_HEADER_MAX + 64U];
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    TEST_ASSERT_TRUE(ykv_config_parse_authorization_header(valid, value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("Bearer canary-token 42", value);

    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("", value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization:", value,
                                                            sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization:   ", value,
                                                            sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("authorization: Bearer x",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer x\r\nX: y",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer\tx",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer x\r",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer x\n",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer x ",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer \xc3\xa9",
                                                            value, sizeof(value)));
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header("Authorization: Bearer x",
                                                            value, 6U));

    snprintf(long_value, sizeof(long_value), "Authorization: ");
    size_t lv_len = strlen(long_value);
    memset(long_value + lv_len, 'a', 400U);
    long_value[lv_len + 400U] = '\0';
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header(long_value, value,
                                                            sizeof(value)));
    /* 360-character value fits and must be accepted. */
    snprintf(long_value, sizeof(long_value), "Authorization: ");
    lv_len = strlen(long_value);
    memset(long_value + lv_len, 'a', 360U);
    long_value[lv_len + 360U] = '\0';
    TEST_ASSERT_TRUE(ykv_config_parse_authorization_header(long_value, value,
                                                            sizeof(value)));
    memset(too_long, 'a', sizeof(too_long) - 1U);
    too_long[sizeof(too_long) - 1U] = '\0';
    memcpy(too_long, "Authorization: ", 15U);
    TEST_ASSERT_FALSE(ykv_config_parse_authorization_header(too_long, value,
                                                            sizeof(value)));
}

static const char *const kPostBody =
    "{"
    "\"wifi\":{\"ssid\":\"home\",\"password\":\"wifi-canary\","
    "\"device_name\":\"yankivo\",\"allow_insecure_http\":true},"
    "\"stt\":{\"base_url\":\"http://stt.local/v1\",\"model_id\":\"whisper-1\","
    "\"authorization_header\":\"Authorization: Bearer stt-canary-0001\","
    "\"language\":\"tr\"},"
    "\"llm\":{\"base_url\":\"http://llm.local/v1\",\"model_id\":\"local-chat\","
    "\"authorization_header\":\"Authorization: Bearer llm-canary-0002\"},"
    "\"tts\":{\"base_url\":\"http://tts.local/v1\",\"model_id\":\"local-tts\","
    "\"voice_id\":\"alloy\",\"authorization_header\":\"Authorization: Bearer tts-canary-0003\"}"
    "}";

static void apply_ok(const ykv_app_config_t *current, const char *body,
                     ykv_app_config_t *candidate)
{
    ykv_config_input_error_t error;
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          ykv_app_config_apply_json(current, body, strlen(body),
                                                    candidate, &error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK, error.status);
    TEST_ASSERT_NULL(error.field);
    TEST_ASSERT_TRUE(ykv_app_config_complete(candidate, NULL, 0U));
}

static void test_full_post_and_public_json(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    char public_json[4096];
    ykv_app_config_defaults(&current);
    apply_ok(&current, kPostBody, &candidate);
    TEST_ASSERT_EQUAL_STRING("home", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("wifi-canary", candidate.network.password);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-0001", candidate.stt.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-canary-0002", candidate.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer tts-canary-0003", candidate.tts.authorization_value);

    TEST_ASSERT_TRUE(ykv_app_config_public_json(&candidate, public_json,
                                                sizeof(public_json)));
    TEST_ASSERT_NULL(strstr(public_json, "canary"));
    TEST_ASSERT_NULL(strstr(public_json, "wifi-canary"));
    TEST_ASSERT_NULL(strstr(public_json, "Authorization"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"password_configured\":true"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"headers_configured\":true"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"complete\":true"));
}

static void test_rejected_post_restores_previous(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    fill_complete(&current);
    memcpy(&candidate, &current, sizeof(candidate));
    candidate.network.ssid[0] = 'X';
    const char *bad = "{\"stt\":{\"base_url\":\"https://stt.local/v1/\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL,
                          ykv_app_config_apply_json(&current, bad, strlen(bad),
                                                    &candidate, &error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL, error.status);
    TEST_ASSERT_EQUAL_STRING("stt.base_url", error.field);
    TEST_ASSERT_EQUAL_STRING("test-ssid", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-0001", candidate.stt.authorization_value);

    const char *mixed =
        "{\"wifi\":{\"ssid\":\"new\"},\"stt\":{\"base_url\":\"https://stt.local/v2\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_URL,
                          ykv_app_config_apply_json(&current, mixed, strlen(mixed),
                                                    &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("test-ssid", candidate.network.ssid);
}

static void test_retain_and_password_null(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    fill_complete(&current);
    const char *retain =
        "{\"wifi\":{\"password\":\"\"},"
        "\"stt\":{\"authorization_header\":\"\"},"
        "\"llm\":{\"authorization_header\":\"\"},"
        "\"tts\":{\"authorization_header\":\"\"}}";
    apply_ok(&current, retain, &candidate);
    TEST_ASSERT_EQUAL_STRING("test-pass", candidate.network.password);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-0001", candidate.stt.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-canary-0002", candidate.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer tts-canary-0003", candidate.tts.authorization_value);

    apply_ok(&current, "{\"wifi\":{\"password\":null}}", &candidate);
    TEST_ASSERT_EQUAL_STRING("", candidate.network.password);
    TEST_ASSERT_TRUE(ykv_app_config_complete(&candidate, NULL, 0U));
}

static void test_http_service_url_allowed_without_flag(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    fill_complete(&current);
    current.network.allow_insecure_http = false;
    const char *body =
        "{\"llm\":{\"base_url\":\"http://192.168.2.10:2099/v1\"}}";
    apply_ok(&current, body, &candidate);
    TEST_ASSERT_FALSE(candidate.network.allow_insecure_http);
    TEST_ASSERT_EQUAL_STRING("http://192.168.2.10:2099/v1",
                             candidate.llm.base_url);
}

static void test_secret_replacement_is_isolated(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    fill_complete(&current);
    const char *body =
        "{\"llm\":{\"authorization_header\":\"Authorization: Basic new-llm-secret\"}}";
    apply_ok(&current, body, &candidate);
    TEST_ASSERT_EQUAL_STRING("Basic new-llm-secret", candidate.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-0001", candidate.stt.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer tts-canary-0003", candidate.tts.authorization_value);
}

static void test_unknown_duplicate_and_type_rejection(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    fill_complete(&current);
    const char *cases[] = {
        "{\"wifi\":{\"ssid\":\"a\",\"ssid\":\"b\"}}",
        "{\"wifi\":{\"ssid\":\"a\"},\"wifi\":{\"ssid\":\"b\"}}",
        "{\"wifi\":{\"ssid\":\"a\",\"unknown\":1}}",
        "{\"stt\":{\"model_id\":5}}",
        "{\"stt\":{\"language\":null}}",
        "{\"wifi\":{\"allow_insecure_http\":\"yes\"}}",
        "{\"cfg\":{\"version\":2}}",
        "{\"wifi\":{\"password_configured\":true}}",
        "{\"wifi\":{\"ssid\":\"bad\\u0000ssid\"}}",
        "[]",
        "{\"wifi\":[]}",
        "{\"wifi\":{\"ssid\":\"a\"}} trailing",
        "{\"wifi\":{\"ssid\":\"a\",}}",
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(&candidate, &current, sizeof(candidate));
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
                              ykv_app_config_apply_json(&current, cases[i],
                                                        strlen(cases[i]), &candidate, &error));
        TEST_ASSERT_EQUAL_STRING("test-ssid", candidate.network.ssid);
        TEST_ASSERT_EQUAL_STRING("Bearer stt-canary-0001",
                                 candidate.stt.authorization_value);
    }
}

static void test_numeric_bounds(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    fill_complete(&current);
    const char *bad[] = {
        "{\"stt\":{\"timeout_s\":0}}",
        "{\"stt\":{\"timeout_s\":65536}}",
        /* Character caps were removed; these unknown fields must be rejected. */
        "{\"llm\":{\"max_chars\":1}}",
        "{\"tts\":{\"max_chars\":1}}",
        "{\"tts\":{\"speed\":49}}",
        "{\"tts\":{\"speed\":201}}",
        "{\"stt\":{\"max_upload_bytes\":\"big\"}}",
        "{\"stt\":{\"timeout_s\":03}}",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
                              ykv_app_config_apply_json(&current, bad[i], strlen(bad[i]),
                                                        &candidate, &error));
    }
    apply_ok(&current, "{\"stt\":{\"timeout_s\":1},\"tts\":{\"speed\":50}}",
             &candidate);
    TEST_ASSERT_EQUAL_UINT16(1, candidate.stt.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(50, candidate.tts_speed_x100);
    apply_ok(&current, "{\"stt\":{\"timeout_s\":121},\"llm\":{\"timeout_s\":600},"
                       "\"tts\":{\"timeout_s\":65535}}", &candidate);
    TEST_ASSERT_EQUAL_UINT16(121, candidate.stt.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(600, candidate.llm.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(65535, candidate.tts.timeout_s);
    /* The removed STT upload cap is ignored on input (old backups/configs
     * stay loadable) and is no longer serialized into backups. */
    apply_ok(&current, "{\"stt\":{\"max_upload_bytes\":192044}}", &candidate);
    char backup[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&candidate, true, backup, sizeof(backup)));
    TEST_ASSERT_NULL(strstr(backup, "max_upload_bytes"));
    /* The authoritative schema is version 4 (character-cap fields removed). */
    TEST_ASSERT_EQUAL_UINT32(4U, APP_CONFIG_SCHEMA_VERSION);
    TEST_ASSERT_EQUAL_UINT32(4U, candidate.version);
}

static void test_body_limits_and_no_error_pointer(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    fill_complete(&current);
    char huge[APP_CONFIG_POST_MAX + 2U];
    memset(huge, ' ', sizeof(huge));
    huge[0] = '{';
    huge[sizeof(huge) - 1U] = '\0';
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_TOO_LARGE,
                          ykv_app_config_apply_json(&current, huge, sizeof(huge) - 1U,
                                                    &candidate, NULL));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
                          ykv_app_config_apply_json(&current, "", 0U, &candidate, NULL));
    char embedded_nul[8] = {'{', '}', '\0', 'x', 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_JSON,
                          ykv_app_config_apply_json(&current, embedded_nul, sizeof(embedded_nul),
                                                    &candidate, NULL));
}

static void test_incomplete_is_not_published(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    ykv_app_config_defaults(&current);
    const char *partial = "{\"wifi\":{\"ssid\":\"only-ssid\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_INCOMPLETE,
                          ykv_app_config_apply_json(&current, partial, strlen(partial),
                                                    &candidate, &error));
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_INCOMPLETE, error.status);
    /* Defaults current has an empty ssid; incomplete POST restores it. */
    TEST_ASSERT_EQUAL_STRING("", candidate.network.ssid);
    TEST_ASSERT_FALSE(candidate.complete);
    char missing[APP_CONFIG_MISSING_MAX];
    ykv_app_config_defaults(&candidate);
    TEST_ASSERT_FALSE(ykv_app_config_complete(&candidate, missing, sizeof(missing)));
    TEST_ASSERT_NOT_NULL(strstr(missing, "stt.base_url"));
    TEST_ASSERT_NOT_NULL(strstr(missing, "llm.headers_configured") == NULL ?
                         strstr(missing, "llm.authorization_header") : "");
}

static void test_store_roundtrip_and_corruption(void)
{
    ykv_app_config_t config;
    ykv_app_config_t decoded_config;
    ykv_config_record_t record;
    ykv_config_record_t decoded;
    uint8_t bytes[4096];
    size_t length = 0U;
    const char *reason = NULL;
    fill_complete(&config);
    TEST_ASSERT_EQUAL_UINT32(0xcbf43926U, ykv_config_store_crc32("123456789", 9U));
    ykv_config_store_record_init(&record, &config, 7U, true);
    TEST_ASSERT_TRUE(ykv_config_record_valid(&record, &reason));
    TEST_ASSERT_EQUAL_STRING("ok", reason);
    TEST_ASSERT_TRUE(ykv_config_record_encode(&record, bytes, sizeof(bytes), &length));
    TEST_ASSERT_EQUAL_UINT32(sizeof(record), length);
    TEST_ASSERT_TRUE(ykv_config_record_decode(&decoded, bytes, length));
    TEST_ASSERT_EQUAL_UINT32(7U, decoded.generation);
    memcpy(&decoded_config, &decoded.config, sizeof(decoded_config));
    TEST_ASSERT_TRUE(ykv_app_config_complete(&decoded_config, NULL, 0U));
    TEST_ASSERT_EQUAL_STRING("Bearer llm-canary-0002",
                             decoded_config.llm.authorization_value);

    bytes[37] ^= 0x5aU;
    TEST_ASSERT_TRUE(ykv_config_record_decode(&decoded, bytes, length));
    TEST_ASSERT_FALSE(ykv_config_record_valid(&decoded, &reason));
    TEST_ASSERT_FALSE(ykv_config_record_decode(&decoded, bytes, length - 1U));

    ykv_config_store_record_init(&record, &config, 7U, true);
    record.config.stt.timeout_s = 0U;
    record.payload_crc32 = ykv_config_store_crc32(&record.config, sizeof(record.config));
    TEST_ASSERT_FALSE(ykv_config_record_valid(&record, &reason));
    TEST_ASSERT_EQUAL_STRING("incomplete", reason);
}

static void test_store_crc_known_vector(void)
{
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_config_store_crc32("", 0U));
    TEST_ASSERT_EQUAL_UINT32(0x414FA339U, ykv_config_store_crc32("The quick brown fox jumps over the lazy dog", 43U));
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_config_store_crc32(NULL, 3U));
}

static void test_wifi_only_stage_json(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    ykv_app_config_defaults(&current);
    const char *stage =
        "{\"wifi\":{\"ssid\":\"home\",\"password\":\"wifi-stage-canary\","
        "\"device_name\":\"yankivo-stage\",\"allow_insecure_http\":true}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          ykv_app_config_apply_wifi_json(&current, stage, strlen(stage),
                                                         &candidate, &error));
    TEST_ASSERT_TRUE(ykv_app_config_wifi_ready(&candidate));
    TEST_ASSERT_FALSE(ykv_app_config_complete(&candidate, NULL, 0U));
    TEST_ASSERT_FALSE(candidate.complete);
    TEST_ASSERT_EQUAL_STRING("home", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("wifi-stage-canary", candidate.network.password);
    char public_json[4096];
    TEST_ASSERT_TRUE(ykv_app_config_public_json(&candidate, public_json, sizeof(public_json)));
    TEST_ASSERT_NULL(strstr(public_json, "wifi-stage-canary"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"wifi_ready\":true"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"complete\":false"));

    const char *retain = "{\"wifi\":{\"ssid\":\"home2\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          ykv_app_config_apply_wifi_json(&candidate, retain, strlen(retain),
                                                         &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("home2", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("wifi-stage-canary", candidate.network.password);

    const char *open = "{\"wifi\":{\"ssid\":\"open-net\",\"password\":null}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          ykv_app_config_apply_wifi_json(&candidate, open, strlen(open),
                                                         &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("open-net", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("", candidate.network.password);

    const char *reject[] = {
        "{\"wifi\":{\"ssid\":\"\"}}",
        "{\"wifi\":{}}",
        "{\"wifi\":{\"ssid\":\"x\",\"unknown\":1}}",
        "{\"stt\":{\"model_id\":\"only-service\"}}",
        "{\"wifi\":{\"ssid\":\"x\"},\"stt\":{\"model_id\":\"mixed\"}}",
        "{\"wifi\":{\"password\":\"new-only\"}}",
    };
    for (size_t i = 0; i < sizeof(reject) / sizeof(reject[0]); ++i) {
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
                              ykv_app_config_apply_wifi_json(&candidate, reject[i],
                                                             strlen(reject[i]), &candidate,
                                                             &error));
        /* Every rejection leaves the previous Wi-Fi stage untouched. */
        TEST_ASSERT_EQUAL_STRING("open-net", candidate.network.ssid);
        TEST_ASSERT_EQUAL_STRING("", candidate.network.password);
        TEST_ASSERT_TRUE(ykv_app_config_wifi_ready(&candidate));
    }
}

static void test_backup_json_plaintext_and_roundtrip(void)
{
    ykv_app_config_t config;
    ykv_app_config_t restored;
    ykv_config_input_error_t error = {0};
    fill_complete(&config);
    strcpy(config.network.password, "wifi-plain-canary");
    strcpy(config.stt.authorization_value, "Bearer stt-plain-canary");
    strcpy(config.llm.authorization_value, "Bearer llm-plain-canary");
    strcpy(config.tts.authorization_value, "Bearer tts-plain-canary");
    config.stt.timeout_s = 65535U;
    config.llm.timeout_s = 45U;
    config.tts.timeout_s = 1U;

    const size_t size = ykv_app_config_backup_json_size(&config, true);
    TEST_ASSERT_TRUE(size > 0U && size <= APP_CONFIG_POST_MAX);
    char json[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&config, true, json, sizeof(json)));
    TEST_ASSERT_EQUAL_UINT32(size, (uint32_t)strlen(json) + 1U);
    /* Plaintext secrets and full Authorization lines are present in the
     * explicit local backup; the normal public GET view remains secret-free. */
    TEST_ASSERT_NOT_NULL(strstr(json, "\"password\":\"wifi-plain-canary\""));
    TEST_ASSERT_NOT_NULL(strstr(json,
        "\"authorization_header\":\"Authorization: Bearer stt-plain-canary\""));
    TEST_ASSERT_NOT_NULL(strstr(json,
        "\"authorization_header\":\"Authorization: Bearer llm-plain-canary\""));
    TEST_ASSERT_NOT_NULL(strstr(json,
        "\"authorization_header\":\"Authorization: Bearer tts-plain-canary\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"schema\":4"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"timeout_s\":65535"));
    TEST_ASSERT_NULL(strstr(json, "\"speed\":\""));
    /* Failed serialization clears the output; re-encode for the round trip. */
    TEST_ASSERT_FALSE(ykv_app_config_backup_json(&config, true, json, size - 1U));
    TEST_ASSERT_FALSE(ykv_app_config_backup_json(&config, true, NULL, sizeof(json)));
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&config, true, json, sizeof(json)));

    /* Restore from clean defaults reproduces every field and secret. */
    ykv_app_config_t other;
    fill_complete(&other);
    strcpy(other.network.password, "stale-password");
    strcpy(other.llm.authorization_value, "Bearer stale-llm");
    strcpy(other.llm.model_id, "stale-model");
    other.llm.timeout_s = 99U;
    ykv_app_config_defaults(&restored);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_backup_json(&other, json, strlen(json),
                                         &restored, &error));
    TEST_ASSERT_EQUAL_STRING("test-ssid", restored.network.ssid);
    TEST_ASSERT_EQUAL_STRING("wifi-plain-canary", restored.network.password);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-plain-canary",
                             restored.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer stt-plain-canary",
                             restored.stt.authorization_value);
    TEST_ASSERT_EQUAL_STRING("Bearer tts-plain-canary",
                             restored.tts.authorization_value);
    TEST_ASSERT_EQUAL_UINT16(65535U, restored.stt.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(45U, restored.llm.timeout_s);
    TEST_ASSERT_EQUAL_UINT16(1U, restored.tts.timeout_s);
    TEST_ASSERT_TRUE(restored.complete);
    TEST_ASSERT_TRUE(ykv_app_config_complete(&restored, NULL, 0U));
    /* Normal GET stays secret-free for the restored record. */
    char public_json[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_public_json(&restored, public_json,
                                                sizeof(public_json)));
    TEST_ASSERT_NULL(strstr(public_json, "plain-canary"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"password_configured\":true"));
    TEST_ASSERT_NOT_NULL(strstr(public_json, "\"headers_configured\":true"));
}

static void test_backup_wifi_only_stage_and_partial_rejection(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error = {0};
    fill_complete(&current);
    strcpy(current.network.password, "current-secret");
    strcpy(current.llm.authorization_value, "Bearer current-llm");

    /* A stopped first-setup Wi-Fi stage serializes without services. */
    ykv_app_config_t stage;
    ykv_app_config_defaults(&stage);
    const char *wifi_only =
        "{\"wifi\":{\"ssid\":\"stage-only\",\"password\":\"stage-pass\","
        "\"device_name\":\"yankivo\",\"allow_insecure_http\":false}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_wifi_json(&stage, wifi_only, strlen(wifi_only),
                                       &stage, &error));
    char json[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&stage, false, json, sizeof(json)));
    TEST_ASSERT_NULL(strstr(json, "\"stt\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"password\":\"stage-pass\""));
    TEST_ASSERT_TRUE(ykv_app_config_backup_json_size(&stage, false) > 0U);
    /* A Wi-Fi-only stage cannot produce a full service backup. */
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ykv_app_config_backup_json_size(&stage, true));

    /* Restore replaces stale current secrets instead of merging over them. */
    ykv_app_config_defaults(&candidate);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_backup_json(&current, json, strlen(json),
                                         &candidate, &error));
    TEST_ASSERT_TRUE(ykv_app_config_wifi_ready(&candidate));
    TEST_ASSERT_FALSE(ykv_app_config_complete(&candidate, NULL, 0U));
    TEST_ASSERT_FALSE(candidate.complete);
    TEST_ASSERT_EQUAL_STRING("stage-only", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("stage-pass", candidate.network.password);
    TEST_ASSERT_EQUAL_STRING("", candidate.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("", candidate.llm.model_id);
    /* The regular full portal POST still rejects the same partial stage on a
     * device that has no complete previous service config to merge over. */
    ykv_app_config_t empty_current;
    ykv_app_config_defaults(&empty_current);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_INCOMPLETE,
        ykv_app_config_apply_json(&empty_current, json, strlen(json),
                                  &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("", candidate.network.ssid);

    /* Arbitrary half-filled service configs stay rejected even on restore. */
    static const char *const half[] = {
        "{\"wifi\":{\"ssid\":\"x\"},\"llm\":{\"base_url\":\"http://llm.local/v1\","
        "\"model_id\":\"m\",\"authorization_header\":\"Authorization: Bearer x\","
        "\"timeout_s\":30}}",
        "{\"wifi\":{\"ssid\":\"x\"},\"stt\":{\"base_url\":\"http://stt.local/v1\","
        "\"model_id\":\"m\",\"authorization_header\":\"Authorization: Bearer x\","
        "\"timeout_s\":30}}",
        "{\"stt\":{\"model_id\":\"only-service\"}}",
        "{\"schema\":3,\"wifi\":{\"ssid\":\"x\"}}",
    };
    for (size_t i = 0; i < sizeof(half) / sizeof(half[0]); ++i) {
        ykv_app_config_t before;
        memset(&before, 0x5a, sizeof(before));
        ykv_app_config_t rejected = before;
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
            ykv_app_config_apply_backup_json(&current, half[i], strlen(half[i]),
                                             &rejected, &error));
        /* Rejected restores leave the candidate at the previous full copy. */
        TEST_ASSERT_EQUAL_STRING("test-ssid", rejected.network.ssid);
        TEST_ASSERT_EQUAL_STRING("current-secret", rejected.network.password);
        TEST_ASSERT_EQUAL_STRING("Bearer current-llm",
                                 rejected.llm.authorization_value);
    }
}

static void test_backup_strict_validation(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error = {0};
    fill_complete(&current);
    char base[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&current, true, base, sizeof(base)));
    /* Duplicate scalar/group members, unknown fields, type errors and trailing
     * garbage are rejected by the same strict parser as POST /api/config. */
    static const char *const extra[] = {
        ",\"schema\":4",
        ",\"unknown\":1",
        ",\"wifi\":{\"ssid\":\"dup\"}",
        ",\"wifi\":{\"max_chars\":1}",
        ",\"tts\":{\"speed\":49}",
        ",\"llm\":{\"timeout_s\":0}",
        ",\"stt\":{\"timeout_s\":65536}",
        ",\"wifi\":{\"password\":12}",
        " trailing",
    };
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); ++i) {
        char body[APP_CONFIG_POST_MAX + 64U];
        const size_t base_len = strlen(base) - 1U;
        TEST_ASSERT_TRUE(base_len + strlen(extra[i]) + 2U < sizeof(body));
        memcpy(body, base, base_len);
        memcpy(body + base_len, extra[i], strlen(extra[i]) + 1U);
        if (strncmp(extra[i], " trailing", 9U) != 0) {
            strcat(body, "}");
        }
        TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_INPUT_OK,
            ykv_app_config_apply_backup_json(&current, body, strlen(body),
                                             &candidate, &error));
        TEST_ASSERT_EQUAL_STRING("test-ssid", candidate.network.ssid);
    }
    /* Top-level schema must be exactly the scalar number 4 when present. */
    const char *bad_schema[] = {
        "{\"schema\":\"4\",\"wifi\":{\"ssid\":\"x\"}}",
        "{\"schema\":1,\"wifi\":{\"ssid\":\"x\"}}",
    };
    for (size_t i = 0; i < sizeof(bad_schema) / sizeof(bad_schema[0]); ++i) {
        TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_NUMBER,
            ykv_app_config_apply_backup_json(&current, bad_schema[i],
                                             strlen(bad_schema[i]),
                                             &candidate, &error));
    }
    /* Leading zeros in numbers, a fractional schema token and an unknown
     * top-level group are rejected before publication. */
    const char *leading_zero = "{\"schema\":04,\"wifi\":{\"ssid\":\"x\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OBJECT,
        ykv_app_config_apply_backup_json(&current, leading_zero,
                                         strlen(leading_zero),
                                         &candidate, &error));
    const char *fractional = "{\"schema\":4.0,\"wifi\":{\"ssid\":\"x\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OBJECT,
        ykv_app_config_apply_backup_json(&current, fractional,
                                         strlen(fractional),
                                         &candidate, &error));
    const char *unknown_top = "{\"foo\":{\"bar\":1},\"wifi\":{\"ssid\":\"x\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_UNKNOWN_FIELD,
        ykv_app_config_apply_backup_json(&current, unknown_top,
                                         strlen(unknown_top),
                                         &candidate, &error));
}

static void test_wifi_update_preserves_stage_and_complete(void)
{
    ykv_app_config_t current;
    ykv_app_config_t candidate;
    ykv_config_input_error_t error;
    ykv_app_config_defaults(&current);
    const char *body =
        "{\"wifi\":{\"ssid\":\"unknown\",\"device_name\":\"yankivo\","
        "\"password\":\"qwerty1234\"}}";
    /* Staged first-setup appcfg: Wi-Fi-only update must save and remain
     * complete=false with default service fields, matching POST /api/wifi. */
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_wifi_json(&current, body, strlen(body),
                                       &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("unknown", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("qwerty1234", candidate.network.password);
    TEST_ASSERT_TRUE(ykv_app_config_wifi_ready(&candidate));
    TEST_ASSERT_FALSE(ykv_app_config_complete(&candidate, NULL, 0U));
    TEST_ASSERT_FALSE(candidate.complete);
    TEST_ASSERT_EQUAL_STRING("", candidate.stt.base_url);
    TEST_ASSERT_EQUAL_STRING("", candidate.llm.model_id);
    TEST_ASSERT_EQUAL_STRING("", candidate.voice_id);

    /* A complete appcfg updated through Wi-Fi-only API keeps services and
     * secrets and remains complete. */
    fill_complete(&current);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_wifi_json(&current, body, strlen(body),
                                       &candidate, &error));
    TEST_ASSERT_EQUAL_STRING("unknown", candidate.network.ssid);
    TEST_ASSERT_EQUAL_STRING("qwerty1234", candidate.network.password);
    TEST_ASSERT_TRUE(candidate.complete);
    TEST_ASSERT_EQUAL_STRING("http://stt.local/v1", candidate.stt.base_url);
    TEST_ASSERT_EQUAL_STRING("Bearer llm-canary-0002",
                             candidate.llm.authorization_value);
    TEST_ASSERT_EQUAL_STRING("alloy", candidate.voice_id);

    /* Legacy backup carrying stt.max_upload_bytes restores; the field is
     * dropped from the serialized output. */
    char old_backup[APP_CONFIG_POST_MAX];
    TEST_ASSERT_TRUE(ykv_app_config_backup_json(&current, true, old_backup,
                                               sizeof(old_backup)));
    TEST_ASSERT_NULL(strstr(old_backup, "max_upload_bytes"));
    char injected[APP_CONFIG_POST_MAX];
    const char *stt = strstr(old_backup, "\"stt\":{");
    TEST_ASSERT_NOT_NULL(stt);
    const size_t at = (size_t)(stt - old_backup);
    const int n = snprintf(injected, sizeof(injected),
                           "%.*s\"stt\":{\"max_upload_bytes\":192044,%s",
                           (int)at, old_backup, old_backup + at + 7U);
    TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(injected));
    ykv_app_config_t restored_legacy;
    ykv_app_config_defaults(&restored_legacy);
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
        ykv_app_config_apply_backup_json(&current, injected, strlen(injected),
                                         &restored_legacy, &error));
    TEST_ASSERT_EQUAL_STRING("test-ssid", restored_legacy.network.ssid);
    TEST_ASSERT_EQUAL_STRING("http://stt.local/v1", restored_legacy.stt.base_url);
}

static void test_stage_record_validity_and_attempt_marker(void)
{
    ykv_app_config_t current;
    ykv_app_config_t stage;
    ykv_config_input_error_t error;
    ykv_config_record_t record;
    const char *reason = NULL;
    ykv_app_config_defaults(&current);
    const char *body = "{\"wifi\":{\"ssid\":\"stage-ssid\"}}";
    TEST_ASSERT_EQUAL_INT(YKV_CONFIG_INPUT_OK,
                          ykv_app_config_apply_wifi_json(&current, body, strlen(body),
                                                         &stage, &error));
    ykv_config_store_record_init(&record, &stage, 4U, false);
    TEST_ASSERT_TRUE(ykv_config_record_valid(&record, &reason));
    TEST_ASSERT_EQUAL_STRING("ok", reason);
    /* Marking a Wi-Fi-only config as complete must be rejected. */
    ykv_config_store_record_init(&record, &stage, 4U, true);
    TEST_ASSERT_FALSE(ykv_config_record_valid(&record, &reason));
    TEST_ASSERT_EQUAL_STRING("incomplete", reason);
    /* Complete=0 cannot hide an empty SSID. */
    ykv_app_config_t empty;
    ykv_app_config_defaults(&empty);
    ykv_config_store_record_init(&record, &empty, 4U, false);
    TEST_ASSERT_FALSE(ykv_config_record_valid(&record, &reason));

    ykv_config_attempt_t attempt;
    bool verified = true;
    ykv_config_attempt_init(&attempt, 9U, false);
    TEST_ASSERT_TRUE(ykv_config_attempt_valid(&attempt));
    TEST_ASSERT_TRUE(ykv_config_attempt_matches(&attempt, 9U, &verified));
    TEST_ASSERT_FALSE(verified);
    TEST_ASSERT_FALSE(ykv_config_attempt_matches(&attempt, 10U, &verified));
    TEST_ASSERT_FALSE(verified);
    ykv_config_attempt_init(&attempt, 9U, true);
    TEST_ASSERT_TRUE(ykv_config_attempt_matches(&attempt, 9U, &verified));
    TEST_ASSERT_TRUE(verified);
    attempt.crc32 ^= 1U;
    TEST_ASSERT_FALSE(ykv_config_attempt_valid(&attempt));
    TEST_ASSERT_FALSE(ykv_config_attempt_matches(&attempt, 9U, &verified));
    TEST_ASSERT_FALSE(verified);
    ykv_config_attempt_init(&attempt, 9U, false);
    attempt.verified = 2U;
    attempt.crc32 = ykv_config_store_crc32(&attempt, offsetof(ykv_config_attempt_t, crc32));
    TEST_ASSERT_FALSE(ykv_config_attempt_valid(&attempt));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_url_contract);
    RUN_TEST(test_endpoint_contract);
    RUN_TEST(test_authorization_header);
    RUN_TEST(test_full_post_and_public_json);
    RUN_TEST(test_rejected_post_restores_previous);
    RUN_TEST(test_retain_and_password_null);
    RUN_TEST(test_http_service_url_allowed_without_flag);
    RUN_TEST(test_secret_replacement_is_isolated);
    RUN_TEST(test_unknown_duplicate_and_type_rejection);
    RUN_TEST(test_numeric_bounds);
    RUN_TEST(test_body_limits_and_no_error_pointer);
    RUN_TEST(test_incomplete_is_not_published);
    RUN_TEST(test_store_roundtrip_and_corruption);
    RUN_TEST(test_store_crc_known_vector);
    RUN_TEST(test_wifi_only_stage_json);
    RUN_TEST(test_wifi_update_preserves_stage_and_complete);
    RUN_TEST(test_backup_json_plaintext_and_roundtrip);
    RUN_TEST(test_backup_wifi_only_stage_and_partial_rejection);
    RUN_TEST(test_backup_strict_validation);
    RUN_TEST(test_stage_record_validity_and_attempt_marker);
    return UNITY_END();
}

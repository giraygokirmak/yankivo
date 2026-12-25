/* Narrow legacy stored-record import checks for removed followup_ms. */
#include "llm_test_config.h"
#include "cJSON.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "compat check failed line %d\n", __LINE__); goto cleanup; } } while (0)

static const char *header_views(const ykv_llm_test_config_t *config)
{
    return config->headers[0].value;
}

int main(void)
{
    int rc = 1;
    ykv_llm_test_config_t config, result_config;
    ykv_config_input_error_t error = {0};
    ykv_llm_test_defaults(&config);
    ykv_llm_test_defaults(&result_config);
    const char *valid =
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"whisper-old\","
        "\"language\":\"tr\",\"silence_ms\":1000,\"followup_ms\":15000,"
        "\"headers\":[{\"name\":\"Authorization\",\"value\":\"Bearer host-test-token\"},"
        "{\"name\":\"X-API-Key\",\"value\":\"secret-value\"}],"
        "\"extras\":[{\"name\":\"max_answer_tokens\",\"type\":\"number\",\"value\":\"200\"}]}";
    CHECK(ykv_llm_test_apply_stored_json(&config, valid, strlen(valid), false,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.silence_ms == 1000U);
    CHECK(config.header_count == 2U);
    CHECK(strcmp(config.headers[0].name, "Authorization") == 0);
    CHECK(strcmp(config.headers[0].value, "Bearer host-test-token") == 0);
    CHECK(strcmp(config.headers[1].name, "X-API-Key") == 0);
    CHECK(strcmp(config.headers[1].value, "secret-value") == 0);
    CHECK(config.extra_count == 1U);
    CHECK(strcmp(config.extras[0].name, "max_answer_tokens") == 0);
    CHECK(config.extras[0].type == YKV_LLM_TEST_EXTRA_NUMBER);
    CHECK(strcmp(config.extras[0].value, "200") == 0);
    CHECK(strstr(header_views(&config), "host-test-token") != NULL);

    /* Narrow legacy values and only one occurrence are accepted. */
    const char *limits[] = {
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":0}",
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":15000}",
    };
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); ++i) {
        ykv_llm_test_defaults(&result_config);
        CHECK(ykv_llm_test_apply_stored_json(&config, limits[i], strlen(limits[i]),
                                             false, &result_config, &error) == YKV_CONFIG_INPUT_OK);
        CHECK(ykv_llm_test_config_valid(&result_config, false));
        /* A partial stored record keeps the existing credential headers. */
        CHECK(result_config.header_count == 2U);
        CHECK(strcmp(result_config.headers[0].value, "Bearer host-test-token") == 0);
        CHECK(strcmp(result_config.headers[1].value, "secret-value") == 0);
    }

    /* New panel path must reject the removed field, not silently migrate it. */
    const char *post = "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":600}";
    ykv_llm_test_defaults(&result_config);
    CHECK(ykv_llm_test_apply_json(&config, post, strlen(post), false,
                                  &result_config, &error) != YKV_CONFIG_INPUT_OK);
    CHECK(error.field != NULL && strcmp(error.field, "unknown") == 0);
    CHECK(result_config.silence_ms == config.silence_ms);
    CHECK(result_config.header_count == 2U);
    CHECK(strcmp(result_config.headers[0].value, "Bearer host-test-token") == 0);

    /* Stored import rejects duplicate/typed/out-of-range legacy values and leaves
     * the candidate as the deep copy of current (rollback). */
    const char *invalid[] = {
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":-1}",
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":15001}",
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":\"600\"}",
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":600,\"followup_ms\":600}",
        "{\"base_url\":\"https://stt.invalid/v1\",\"model_id\":\"m\",\"followup_ms\":null}",
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        ykv_llm_test_defaults(&result_config);
        CHECK(ykv_llm_test_apply_stored_json(&config, invalid[i], strlen(invalid[i]),
                                             false, &result_config, &error) != YKV_CONFIG_INPUT_OK);
        CHECK(result_config.silence_ms == config.silence_ms);
        CHECK(result_config.header_count == 2U);
        CHECK(strcmp(result_config.headers[0].value, "Bearer host-test-token") == 0);
        CHECK(strcmp(result_config.headers[1].value, "secret-value") == 0);
        CHECK(ykv_llm_test_config_valid(&result_config, false) ==
              ykv_llm_test_config_valid(&config, false));
    }

    /* Success-form insert of the old field in backup form retains all real data,
     * while the encoded result and backup payload omit it. */
    char encoded[YKV_LLM_TEST_JSON_MAX];
    CHECK(ykv_llm_test_encode_json(&config, encoded, sizeof(encoded)));
    CHECK(strstr(encoded, "\"followup_ms\"") == NULL);
    CHECK(strstr(encoded, "host-test-token") != NULL);
    CHECK(strstr(encoded, "secret-value") != NULL);
    CHECK(strstr(encoded, "\"max_answer_tokens\"") != NULL);
    CHECK(strstr(encoded, "\"value\":\"200\"") != NULL);
    const char *old_backup =
        "{\"schema\":4,\"appcfg\":{\"schema\":4,\"wifi\":{\"ssid\":\"host\","
        "\"password\":\"password1\",\"device_name\":\"yankivo\","
        "\"allow_insecure_http\":false}},\"llmtest\":null,\"ttstest\":null,"
        "\"stttest\":{\"base_url\":\"https://stt.invalid/v1\","
        "\"model_id\":\"m\",\"silence_ms\":700,\"followup_ms\":4200}}";
    ykv_backup_document_t document;
    CHECK(ykv_backup_parse_json(old_backup, strlen(old_backup), &document, &error));
    ykv_llm_test_defaults(&result_config);
    CHECK(ykv_llm_test_apply_stored_json(&config, document.stttest, document.stttest_length,
                                         true, &result_config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(result_config.silence_ms == 700U);
    CHECK(result_config.header_count == 2U);
    CHECK(strcmp(result_config.headers[0].value, "Bearer host-test-token") == 0);
    CHECK(strcmp(result_config.headers[1].value, "secret-value") == 0);
    CHECK(result_config.extra_count == 1U);
    CHECK(strcmp(result_config.extras[0].value, "200") == 0);
    rc = 0;
cleanup:
    ykv_llm_test_wipe(&config);
    ykv_llm_test_wipe(&result_config);
    if (rc == 0) puts("narrow stored followup_ms migration and rollback: PASS");
    return rc;
}

/* HOST-UNIT smoke test for followup_ms. No hardware or provider I/O. */
#include "llm_test_config.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                     \
            (void)fprintf(stderr, "followup_ms check failed at line %d\n",     \
                          __LINE__);                                            \
            result = 1;                                                         \
            goto cleanup;                                                       \
        }                                                                      \
    } while (false)

static const char legacy[] =
    "{\"base_url\":\"https://api.example.com/v1\","
    "\"model_id\":\"whisper-1\",\"language\":\"tr\",\"headers\":["
    "{\"name\":\"Authorization\",\"value\":\"Bearer host-test-token\"}]}";

int main(void)
{
    char *backup = NULL;
    int result = 0;
    ykv_llm_test_config_t config;
    ykv_config_input_error_t error = {0};
    ykv_llm_test_defaults(&config);

    CHECK(config.followup_ms == 8000U);
    CHECK(ykv_llm_test_followup_ms(NULL) == 8000U);
    CHECK(ykv_llm_test_apply_json(&config, legacy, strlen(legacy), false,
                                  &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 8000U); /* partial POST keeps new default. */

    config.followup_ms = 5000U;
    CHECK(ykv_llm_test_apply_json(&config, "{\"silence_ms\":450}", 18U, false,
                                  &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 5000U);
    CHECK(config.silence_ms == 450U);

    CHECK(ykv_llm_test_apply_stored_json(&config, legacy, strlen(legacy), false,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 0U); /* stored legacy record preserves off. */
    CHECK(ykv_llm_test_apply_json(&config, legacy, strlen(legacy), false,
                                  &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 0U); /* partial POST keeps restored off. */

    const unsigned valid[] = {0U, 5000U, 8000U, 15000U};
    for (size_t i = 0U; i < sizeof(valid) / sizeof(valid[0]); ++i) {
        char body[48];
        (void)snprintf(body, sizeof(body), "{\"followup_ms\":%u}", valid[i]);
        CHECK(ykv_llm_test_apply_json(&config, body, strlen(body), false,
                                      &config, &error) == YKV_CONFIG_INPUT_OK);
        CHECK(config.followup_ms == valid[i]);
        CHECK(ykv_stt_test_config_valid(&config, false));
    }
    const char *invalid[] = {
        "{\"followup_ms\":-1}", "{\"followup_ms\":15001}",
        "{\"followup_ms\":500.5}", "{\"followup_ms\":\"8000\"}",
        "{\"followup_ms\":0,\"followup_ms\":8000}",
    };
    for (size_t i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        CHECK(ykv_llm_test_apply_json(&config, invalid[i], strlen(invalid[i]),
                                      false, &config, &error) != YKV_CONFIG_INPUT_OK);
        CHECK(error.field != NULL && strcmp(error.field, "followup_ms") == 0);
    }
    config.followup_ms = 15001U;
    CHECK(!ykv_stt_test_config_valid(&config, false));
    CHECK(ykv_llm_test_followup_ms(&config) == 8000U);
    config.followup_ms = 10000U;

    char stored[YKV_LLM_TEST_JSON_MAX];
    CHECK(ykv_llm_test_encode_json(&config, stored, sizeof(stored)));
    CHECK(strstr(stored, "\"followup_ms\":10000") != NULL);
    CHECK(ykv_llm_test_apply_stored_json(&config, stored, strlen(stored), false,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 10000U);

    /* Backup keeps the appcfg schema unchanged; stttest is an inner document. */
    const char appcfg[] =
        "{\"schema\":4,\"wifi\":{\"ssid\":\"host\",\"password\":\"password1\","
        "\"device_name\":\"yankivo\",\"allow_insecure_http\":false}}";
    const ykv_backup_parts_t parts = {
        .appcfg_json = appcfg,
        .appcfg_length = strlen(appcfg),
        .stttest_json = stored,
        .stttest_length = strlen(stored),
    };
    const size_t backup_size = ykv_backup_json_size(&parts);
    CHECK(backup_size > 0U && backup_size <= YKV_BACKUP_JSON_MAX);
    backup = (char *)malloc(backup_size);
    CHECK(backup != NULL);
    CHECK(ykv_backup_json(&parts, backup, backup_size));
    CHECK(strstr(backup, "\"followup_ms\":10000") != NULL);
    ykv_backup_document_t document;
    CHECK(ykv_backup_parse_json(backup, backup_size - 1U, &document, &error));
    CHECK(document.stttest_length == strlen(stored));
    CHECK(ykv_llm_test_apply_stored_json(&config, document.stttest,
                                         document.stttest_length, true,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.followup_ms == 10000U);
    free(backup);
    backup = NULL;

    ykv_llm_test_wipe(&config);
    puts("followup_ms config/partial/legacy/serialization smoke: PASS");
    return 0;

cleanup:
    free(backup);
    ykv_llm_test_wipe(&config);
    return result;
}

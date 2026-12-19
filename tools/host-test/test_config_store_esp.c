/* HOST-MOCK NVS evidence only. This is not physical NVS power-cut evidence. */
#include "unity.h"
#include "config_store.h"
#include "nvs_mock.h"
#include "esp_err.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int entry_find(const char *key)
{
    return ykv_nvs_mock_entry_find("nvs", YKV_CONFIG_STORE_NAMESPACE, key);
}

static uint8_t *entry_bytes(int index)
{
    return ykv_nvs_mock_entry_data(index);
}

void setUp(void)
{
    ykv_nvs_mock_reset();
}

void tearDown(void) {}
static void complete_config(ykv_app_config_t *c, const char *ssid)
{
    ykv_app_config_defaults(c);
    snprintf(c->network.ssid, sizeof(c->network.ssid), "%s", ssid);
    strcpy(c->network.password, "host-mock-password");
    strcpy(c->network.device_name, "host-mock");
    ykv_service_config_t *services[3] = {&c->stt, &c->llm, &c->tts};
    const char *models[3] = {"stt", "llm", "tts"};
    for (unsigned i = 0; i < 3U; ++i) {
        strcpy(services[i]->base_url, i == 0 ? "https://stt.invalid/v1" :
                                                   i == 1 ? "https://llm.invalid/v1" :
                                                                   "https://tts.invalid/v1");
        strcpy(services[i]->model_id, models[i]);
        strcpy(services[i]->authorization_value, "Bearer mock-not-provider");
    }
    strcpy(c->voice_id, "alloy");
    TEST_ASSERT_TRUE(ykv_app_config_complete(c, NULL, 0));
}

static void test_open_failure_does_not_close_invalid_handle(void)
{
    ykv_app_config_t loaded;
    const char *error = NULL;
    ykv_nvs_mock_set_open_result(ESP_FAIL);
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_IO,
                      ykv_config_store_load(&loaded, NULL, &error));
    TEST_ASSERT_EQUAL(0, ykv_nvs_mock_close_count());
    ykv_nvs_mock_set_open_result(ESP_OK);
}

static void test_save_load_and_wrong_length(void)
{
    ykv_app_config_t saved, readback;
    uint32_t generation = 0;
    complete_config(&saved, "old");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&saved, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, &generation, NULL));
    TEST_ASSERT_EQUAL_STRING("old", readback.network.ssid);
    const int i = entry_find(YKV_CONFIG_STORE_META_KEY);
    TEST_ASSERT_GREATER_THAN(-1, i);
    ykv_config_store_meta_t *meta = (ykv_config_store_meta_t *)entry_bytes(i);
    meta->active_generation = 0U;
    TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, NULL, NULL));
}

static void test_fault_after_every_commit_restores_or_rejects(void)
{
    ykv_app_config_t previous, candidate;
    complete_config(&previous, "previous");
    complete_config(&candidate, "candidate");
    for (int fail = 2; fail <= 4; ++fail) {
        char case_name[32];
        (void)snprintf(case_name, sizeof(case_name), "commit_fault_%d", fail);
        setUp();
        uint32_t generation = 0;
        TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&previous, &generation, NULL));
        /* Failure numbers are relative to the candidate transaction, not its
         * already-validated prerequisite. Reset both fixture fields so a
         * reported save failure is caused by this injected commit fault. */
        ykv_nvs_mock_reset_write_commits();
        ykv_nvs_mock_set_fail_write_commit(fail);
        TEST_ASSERT_NOT_EQUAL_MESSAGE(YKV_CONFIG_STORE_OK,
                                      ykv_config_store_save(&candidate, &generation, NULL),
                                      case_name);
        ykv_app_config_t loaded;
        memset(&loaded, 0, sizeof(loaded));
        const ykv_config_store_status_t loaded_status =
            ykv_config_store_load(&loaded, NULL, NULL);
        /* A failed candidate save must preserve an already committed record,
         * not merely avoid loading the candidate. Both public metadata and the
         * raw active blob must still name the original published generation. */
        TEST_ASSERT_EQUAL_MESSAGE(YKV_CONFIG_STORE_OK, loaded_status, case_name);
        TEST_ASSERT_EQUAL_MESSAGE(0, strcmp("previous", loaded.network.ssid), case_name);
        const int i = entry_find(YKV_CONFIG_STORE_ACTIVE_KEY);
        TEST_ASSERT_GREATER_THAN_MESSAGE(-1, i, case_name);
        ykv_config_record_t record;
        memcpy(&record, entry_bytes(i), sizeof(record));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(1U, record.generation, case_name);
        memset(&loaded, 0, sizeof(loaded));
    }
}

static void test_old_schema_rejected_then_first_setup_replaces(void)
{
    ykv_app_config_t saved, stage, readback;
    uint32_t generation = 0;
    complete_config(&saved, "old-schema-ssid");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&saved, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    const int meta_index = entry_find(YKV_CONFIG_STORE_META_KEY);
    TEST_ASSERT_GREATER_THAN(-1, meta_index);
    ykv_config_store_meta_t *meta = (ykv_config_store_meta_t *)entry_bytes(meta_index);
    meta->schema = 3U; /* Simulate a pre-schema-4 device record. */

    const char *error = NULL;
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_BAD_SCHEMA,
                      ykv_config_store_load(&readback, &generation, &error));
    TEST_ASSERT_NOT_NULL(error);
    TEST_ASSERT_EQUAL(0, strcmp("bad_schema", error));

    ykv_app_config_defaults(&stage);
    snprintf(stage.network.ssid, sizeof(stage.network.ssid), "%s", "first-setup-ssid");
    strcpy(stage.network.password, "first-setup-password");
    generation = 99U;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_save_stage(&stage, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    TEST_ASSERT_EQUAL_STRING("first-setup-ssid", readback.network.ssid);
    TEST_ASSERT_EQUAL_STRING("first-setup-password", readback.network.password);
    TEST_ASSERT_FALSE(ykv_app_config_complete(&readback, NULL, 0U));
}

static void test_failed_first_setup_write_does_not_poison_retry(void)
{
    ykv_app_config_t saved, readback;
    uint32_t generation = 0;
    complete_config(&saved, "first-setup-retry");
    ykv_nvs_mock_reset_write_commits();
    ykv_nvs_mock_set_fail_write_commit(2); /* Fail the pending meta commit during first save. */
    const char *error = NULL;
    TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_STORE_OK,
                          ykv_config_store_save(&saved, &generation, &error));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND,
                      ykv_config_store_load(&readback, NULL, NULL));
    ykv_nvs_mock_set_fail_write_commit(-1);
    ykv_nvs_mock_reset_write_commits();
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&saved, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("first-setup-retry", readback.network.ssid);
}

static void test_corrupt_current_schema_is_not_overwritten(void)
{
    ykv_app_config_t saved, stage, readback;
    uint32_t generation = 0;
    complete_config(&saved, "current-schema");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&saved, &generation, NULL));
    const int meta_index = entry_find(YKV_CONFIG_STORE_META_KEY);
    TEST_ASSERT_GREATER_THAN(-1, meta_index);
    ykv_config_store_meta_t *meta = (ykv_config_store_meta_t *)entry_bytes(meta_index);
    meta->pending_generation = 2U; /* Schema 4 but not a committed meta record. */

    ykv_app_config_defaults(&stage);
    snprintf(stage.network.ssid, sizeof(stage.network.ssid), "%s", "must-not-replace");
    const char *error = NULL;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_BAD_SCHEMA,
                      ykv_config_store_save_stage(&stage, &generation, &error));
    TEST_ASSERT_EQUAL(0, strcmp("bad_schema", error));
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_BAD_SCHEMA,
                      ykv_config_store_load(&readback, NULL, NULL));
}

static void test_pending_and_clear(void)
{
    ykv_app_config_t saved, readback;
    complete_config(&saved, "first");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_save(&saved, NULL, NULL));
    int i = entry_find(YKV_CONFIG_STORE_META_KEY);
    ykv_config_store_meta_t *meta = (ykv_config_store_meta_t *)entry_bytes(i);
    meta->pending_generation = 2U;
    TEST_ASSERT_NOT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, NULL, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_clear(NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND, ykv_config_store_load(&readback, NULL, NULL));
}

static void test_stage_save_attempt_and_clear(void)
{
    ykv_app_config_t stage, readback, complete;
    uint32_t generation = 0;
    ykv_app_config_defaults(&stage);
    snprintf(stage.network.ssid, sizeof(stage.network.ssid), "%s", "stage-ssid");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_INVALID_ARGUMENT,
                      ykv_config_store_save(&stage, &generation, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_save_stage(&stage, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(1U, generation);
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, &generation, NULL));
    TEST_ASSERT_TRUE(ykv_app_config_wifi_ready(&readback));
    TEST_ASSERT_FALSE(ykv_app_config_complete(&readback, NULL, 0U));
    TEST_ASSERT_FALSE(readback.complete);

    ykv_config_attempt_t attempt;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND,
                      ykv_config_store_attempt_load(&attempt, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_attempt_save(1U, false, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_attempt_load(&attempt, NULL));
    bool verified = true;
    TEST_ASSERT_TRUE(ykv_config_attempt_matches(&attempt, 1U, &verified));
    TEST_ASSERT_FALSE(verified);
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_attempt_save(1U, true, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_attempt_load(&attempt, NULL));
    TEST_ASSERT_TRUE(ykv_config_attempt_matches(&attempt, 1U, &verified));
    TEST_ASSERT_TRUE(verified);
    TEST_ASSERT_FALSE(ykv_config_attempt_matches(&attempt, 2U, &verified));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_INVALID_ARGUMENT,
                      ykv_config_store_attempt_save(0U, true, NULL));

    const int attempt_entry = entry_find(YKV_CONFIG_STORE_ATTEMPT_KEY);
    TEST_ASSERT_GREATER_THAN(-1, attempt_entry);
    entry_bytes(attempt_entry)[0] ^= 0x5aU;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_BAD_SCHEMA,
                      ykv_config_store_attempt_load(&attempt, NULL));

    complete_config(&complete, "full-after-stage");
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_save_stage(&complete, &generation, NULL));
    TEST_ASSERT_EQUAL_UINT32(2U, generation);
    memset(&readback, 0, sizeof(readback));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_load(&readback, NULL, NULL));
    TEST_ASSERT_TRUE(ykv_app_config_complete(&readback, NULL, 0U));

    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_clear(NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND,
                      ykv_config_store_attempt_load(&attempt, NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND, ykv_config_store_load(&readback, NULL, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_open_failure_does_not_close_invalid_handle);
    RUN_TEST(test_save_load_and_wrong_length);
    TEST_ASSERT_GREATER_THAN(0, ykv_nvs_mock_close_count());
    RUN_TEST(test_fault_after_every_commit_restores_or_rejects);
    RUN_TEST(test_old_schema_rejected_then_first_setup_replaces);
    RUN_TEST(test_failed_first_setup_write_does_not_poison_retry);
    RUN_TEST(test_corrupt_current_schema_is_not_overwritten);
    RUN_TEST(test_pending_and_clear);
    RUN_TEST(test_stage_save_attempt_and_clear);
    puts("HOST-MOCK NVS: no physical power-cut or device acceptance");
    return UNITY_END();
}

/* HOST-MOCK NVS evidence for the test-panel config store in the shared nvs partition.
 * This is not physical power-cut or device acceptance evidence. */
#include "unity.h"
#include "llm_test_store.h"
#include "config_store.h"
#include "nvs_mock.h"
#include "alloc_budget.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void setUp(void)
{
    ykv_nvs_mock_reset();
}

void tearDown(void) {}

static void make_test_config(ykv_llm_test_config_t *config,
                             const char *model_id, const char *voice_id,
                             const char *language)
{
    ykv_llm_test_defaults(config);
    (void)snprintf(config->base_url, sizeof(config->base_url),
                   "http://192.168.2.10:2099/v1");
    (void)snprintf(config->model_id, sizeof(config->model_id), "%s", model_id);
    if (voice_id != NULL)
        (void)snprintf(config->voice_id, sizeof(config->voice_id), "%s", voice_id);
    if (language != NULL)
        (void)snprintf(config->language, sizeof(config->language), "%s", language);
    config->timeout_s = 120U;
    config->header_count = 1U;
    (void)snprintf(config->headers[0].name, sizeof(config->headers[0].name),
                   "Authorization");
    (void)snprintf(config->headers[0].value, sizeof(config->headers[0].value),
                   "Bearer test-canary");
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(config, true));
}

static void make_complete_app_config(ykv_app_config_t *config)
{
    ykv_app_config_defaults(config);
    (void)snprintf(config->network.ssid, sizeof(config->network.ssid), "host-ssid");
    (void)snprintf(config->network.password, sizeof(config->network.password),
                   "host-password");
    (void)snprintf(config->network.device_name, sizeof(config->network.device_name),
                   "host-mock");
    ykv_service_config_t *services[3] = {&config->stt, &config->llm, &config->tts};
    const char *models[3] = {"stt", "llm", "tts"};
    for (unsigned i = 0U; i < 3U; ++i) {
        (void)snprintf(services[i]->base_url, sizeof(services[i]->base_url),
                       "https://%s.invalid/v1", models[i]);
        (void)snprintf(services[i]->model_id, sizeof(services[i]->model_id),
                       "%s", models[i]);
        (void)snprintf(services[i]->authorization_value,
                       sizeof(services[i]->authorization_value),
                       "Bearer mock-not-provider");
    }
    (void)snprintf(config->voice_id, sizeof(config->voice_id), "alloy");
    TEST_ASSERT_TRUE(ykv_app_config_complete(config, NULL, 0U));
}

static void test_keyed_save_load_and_clear(void)
{
    ykv_llm_test_config_t llm, tts, stt, loaded;
    make_test_config(&llm, "openclaw/main", NULL, NULL);
    make_test_config(&tts, "tts-1", "alloy", NULL);
    make_test_config(&stt, "whisper-1", NULL, "en");
    stt.silence_ms = 450U;
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&llm, true));
    TEST_ASSERT_TRUE(ykv_tts_test_config_valid(&tts, true));
    TEST_ASSERT_TRUE(ykv_stt_test_config_valid(&stt, true));
    const char *error = NULL;
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, &llm,
                                                  &error));
    TEST_ASSERT_NULL(error);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_TTS_TEST_STORE_KEY, &tts,
                                                  &error));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_STT_TEST_STORE_KEY, &stt,
                                                  &error));

    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("openclaw/main", loaded.model_id);
    TEST_ASSERT_EQUAL_UINT16(120U, loaded.timeout_s);
    TEST_ASSERT_EQUAL_STRING("Bearer test-canary", loaded.headers[0].value);
    ykv_llm_test_wipe(&loaded);

    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("alloy", loaded.voice_id);
    ykv_llm_test_wipe(&loaded);

    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("en", loaded.language);
    TEST_ASSERT_EQUAL_UINT16(450U, loaded.silence_ms);
    ykv_llm_test_wipe(&loaded);

    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_clear_key(YKV_LLM_TEST_STORE_KEY,
                                                   &error));
    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("not_found", error);
    TEST_ASSERT_EQUAL_STRING("", loaded.base_url);
    ykv_llm_test_wipe(&loaded);

    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY,
                                                  &loaded, &error));
    ykv_llm_test_wipe(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_clear_key(YKV_LLM_TEST_STORE_KEY,
                                                   &error));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_clear_key(YKV_TTS_TEST_STORE_KEY,
                                                   &error));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_clear_key(YKV_STT_TEST_STORE_KEY,
                                                   &error));
    ykv_llm_test_wipe(&llm);
    ykv_llm_test_wipe(&tts);
    ykv_llm_test_wipe(&stt);
}

static void test_long_prompt_roundtrip_and_oversized_record(void)
{
    const size_t prompt_length = 18606U;
    char *prompt = (char *)malloc(prompt_length + 1U);
    TEST_ASSERT_NOT_NULL(prompt);
    memset(prompt, 's', prompt_length);
    prompt[prompt_length] = '\0';

    ykv_llm_test_config_t config;
    make_test_config(&config, "openclaw/main", NULL, NULL);
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&config, prompt));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)prompt_length,
                             (uint32_t)config.system_prompt_length);
    const size_t stored_size = ykv_llm_test_json_size(&config, false);
    TEST_ASSERT_TRUE(stored_size > prompt_length);
    TEST_ASSERT_TRUE(stored_size <= YKV_LLM_TEST_JSON_MAX);
    const char *error = NULL;
    /* Reproduce the board's ~110 KiB largest-free-block pressure during a
     * near-budget panel save: hold an independent prompt-sized buffer to model
     * the candidate prompt while save allocates its own NVS JSON blob. */
    ykv_alloc_budget_begin(110592U);
    char *panel_prompt_probe = (char *)malloc(prompt_length + 1U);
    TEST_ASSERT_NOT_NULL(panel_prompt_probe);
    /* Keep the probe allocation observable at -O3 (GCC otherwise elides an
     * unused malloc/free pair as a dead allocation). */
    memset(panel_prompt_probe, 'p', prompt_length + 1U);
    static volatile char *probe_sink;
    probe_sink = panel_prompt_probe;
    (void)probe_sink;
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, &config,
                                                  &error));
    ykv_alloc_budget_end();
    TEST_ASSERT_TRUE(ykv_alloc_budget_peak() >= prompt_length + stored_size);
    probe_sink = NULL;
    free(panel_prompt_probe);
    const int entry = ykv_nvs_mock_entry_find("nvs",
                                              YKV_LLM_TEST_STORE_NAMESPACE,
                                              YKV_LLM_TEST_STORE_KEY);
    TEST_ASSERT_GREATER_THAN(-1, entry);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(stored_size - 1U),
                             (uint32_t)ykv_nvs_mock_entry_size(entry));

    ykv_llm_test_config_t loaded;
    ykv_llm_test_defaults(&loaded);
    ykv_alloc_budget_begin(110592U);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    ykv_alloc_budget_end();
    TEST_ASSERT_TRUE(ykv_alloc_budget_peak() > 0U);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)prompt_length,
                             (uint32_t)loaded.system_prompt_length);
    TEST_ASSERT_EQUAL_STRING(prompt, loaded.system_prompt);
    TEST_ASSERT_EQUAL_STRING("Bearer test-canary", loaded.headers[0].value);
    ykv_llm_test_wipe(&loaded);

    /* A corrupted record must be rejected cleanly and leave defaults. */
    const char *bad_blob = "{\"schema\":1,\"system_prompt\":";
    const int bad_entry = ykv_nvs_mock_entry_find(
        "nvs", YKV_LLM_TEST_STORE_NAMESPACE,
        YKV_LLM_TEST_STORE_KEY);
    TEST_ASSERT_GREATER_THAN(-1, bad_entry);
    TEST_ASSERT_EQUAL(ESP_OK, ykv_nvs_mock_entry_write(bad_entry, bad_blob,
                                                       strlen(bad_blob)));
    ykv_llm_test_defaults(&loaded);
    error = NULL;
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_BAD_SCHEMA,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("bad_schema", error);
    TEST_ASSERT_NULL(loaded.system_prompt);
    TEST_ASSERT_EQUAL_STRING("", loaded.base_url);
    ykv_llm_test_wipe(&loaded);
    /* Re-commit the valid record so the oversized-save rejection below still
     * verifies preservation of the committed record rather than the corruption
     * probe. */
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY,
                                                  &config, &error));

    const size_t oversized_length = YKV_LLM_TEST_JSON_MAX;
    char *oversized_text = (char *)malloc(oversized_length + 1U);
    TEST_ASSERT_NOT_NULL(oversized_text);
    memset(oversized_text, 'x', oversized_length);
    oversized_text[oversized_length] = '\0';
    ykv_llm_test_config_t oversized;
    make_test_config(&oversized, "openclaw/main", NULL, NULL);
    TEST_ASSERT_TRUE(ykv_llm_test_set_system_prompt(&oversized,
                                                    oversized_text));
    TEST_ASSERT_TRUE(ykv_llm_test_config_valid(&oversized, true));
    TEST_ASSERT_TRUE(ykv_llm_test_json_size(&oversized, false) >
                     YKV_LLM_TEST_JSON_MAX);
    error = NULL;
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_IO,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY,
                                                  &oversized, &error));
    TEST_ASSERT_EQUAL_STRING("too_large", error);
    /* The rejected save must not damage the previously committed record. */
    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)prompt_length,
                             (uint32_t)loaded.system_prompt_length);
    TEST_ASSERT_EQUAL_STRING(prompt, loaded.system_prompt);
    ykv_llm_test_wipe(&loaded);
    ykv_llm_test_wipe(&oversized);
    ykv_llm_test_wipe(&config);
    free(oversized_text);
    free(prompt);
}

static void test_erase_all_clears_test_namespace_only(void)
{
    ykv_app_config_t app_config, app_loaded;
    make_complete_app_config(&app_config);
    uint32_t generation = 0U;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_save(&app_config, &generation, NULL));
    ykv_llm_test_config_t llm, tts;
    make_test_config(&llm, "openclaw/main", NULL, NULL);
    make_test_config(&tts, "tts-1", "alloy", NULL);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, &llm,
                                                  NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_TTS_TEST_STORE_KEY, &tts,
                                                  NULL));

    const char *error = NULL;
    ykv_nvs_mock_reset_write_commits();
    ykv_nvs_mock_set_fail_write_commit(1);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_IO,
                      ykv_llm_test_store_erase_all(&error));
    TEST_ASSERT_EQUAL_STRING("store_erase", error);
    ykv_nvs_mock_reset_write_commits();
    ykv_nvs_mock_set_fail_write_commit(-1);

    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_erase_all(&error));
    TEST_ASSERT_NULL(error);
    ykv_llm_test_config_t loaded;
    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
                      ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY,
                                                  &loaded, &error));
    ykv_llm_test_wipe(&loaded);

    /* The main appcfg partition must be untouched by the test-store erase. */
    memset(&app_loaded, 0, sizeof(app_loaded));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_load(&app_loaded, &generation, NULL));
    TEST_ASSERT_EQUAL_STRING("host-ssid", app_loaded.network.ssid);

    /* Factory-reset sequence: clear appcfg and erase the test partition. */
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK, ykv_config_store_clear(NULL));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_NOT_FOUND,
                      ykv_config_store_load(&app_loaded, NULL, NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_erase_all(NULL));
    /* The partition is reusable after erasure. */
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, &llm,
                                                  &error));
    ykv_llm_test_defaults(&loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                      ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY,
                                                  &loaded, &error));
    TEST_ASSERT_EQUAL_STRING("openclaw/main", loaded.model_id);
    ykv_llm_test_wipe(&loaded);
    ykv_llm_test_wipe(&llm);
    ykv_llm_test_wipe(&tts);
}

static void test_raw_snapshot_restore_never_erases(void)
{
    /* Simulate the portal restore sequence per key: validate/encode in caller
     * memory, snapshot existing raw blobs, replace keys individually (or clear
     * a key when the backup record is null), then roll back on a publish/store
     * failure. No erase_all/erase_partition may occur. */
    ykv_app_config_t app_config, app_loaded;
    make_complete_app_config(&app_config);
    uint32_t app_generation = 0U;
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_save(&app_config, &app_generation, NULL));

    ykv_llm_test_config_t old_llm, old_tts, new_stt, llm_loaded, tts_loaded;
    make_test_config(&old_llm, "old-llm", NULL, NULL);
    make_test_config(&old_tts, "old-tts", "alloy", NULL);
    make_test_config(&new_stt, "restored-stt", NULL, "en");
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, &old_llm, NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_save_key(YKV_TTS_TEST_STORE_KEY, &old_tts, NULL));
    /* stttest is absent before restore. */
    char *absent_data = (char *)0x1;
    size_t absent_len = 7U;
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
        ykv_llm_test_store_read_raw(YKV_STT_TEST_STORE_KEY, &absent_data,
                                    &absent_len, NULL));
    TEST_ASSERT_NULL(absent_data);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)absent_len);

    /* Snapshot every test key exactly like backup_restore_post. */
    char *snap[3] = {NULL, NULL, NULL};
    size_t snap_len[3] = {0U, 0U, 0U};
    bool existed[3] = {false, false, false};
    static const char *const keys[3] = {
        YKV_LLM_TEST_STORE_KEY, YKV_TTS_TEST_STORE_KEY, YKV_STT_TEST_STORE_KEY,
    };
    for (int i = 0; i < 3; ++i) {
        const ykv_llm_test_store_status_t r = ykv_llm_test_store_read_raw(
            keys[i], &snap[i], &snap_len[i], NULL);
        TEST_ASSERT_TRUE(r == YKV_LLM_TEST_STORE_OK ||
                         r == YKV_LLM_TEST_STORE_NOT_FOUND);
        existed[i] = r == YKV_LLM_TEST_STORE_OK;
        if (existed[i]) {
            TEST_ASSERT_TRUE(snap_len[i] > 0U && snap[i] != NULL);
        }
    }

    /* Restore: llm replaced, tts cleared (backup null), stt created. Every
     * key is written individually and committed; the appcfg entry survives. */
    char llm_json[YKV_LLM_TEST_JSON_MAX];
    char stt_json[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&old_llm, llm_json, sizeof(llm_json)));
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&new_stt, stt_json, sizeof(stt_json)));
    /* The portal receives validated raw JSON slices, not renamed keys. */
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_write_raw(YKV_LLM_TEST_STORE_KEY, llm_json,
                                     strlen(llm_json), NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_clear_key(YKV_TTS_TEST_STORE_KEY, NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_write_raw(YKV_STT_TEST_STORE_KEY, stt_json,
                                     strlen(stt_json), NULL));
    memset(&llm_loaded, 0, sizeof(llm_loaded));
    ykv_llm_test_defaults(&llm_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY, &llm_loaded, NULL));
    TEST_ASSERT_EQUAL_STRING("old-llm", llm_loaded.model_id);
    ykv_llm_test_wipe(&llm_loaded);
    ykv_llm_test_defaults(&llm_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
        ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, &llm_loaded, NULL));
    ykv_llm_test_wipe(&llm_loaded);
    ykv_llm_test_defaults(&tts_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, &tts_loaded, NULL));
    TEST_ASSERT_EQUAL_STRING("restored-stt", tts_loaded.model_id);
    TEST_ASSERT_EQUAL_STRING("en", tts_loaded.language);
    /* An older record without the removed extra timeout remains restorable. */
    const char *legacy_json =
        "{\"schema\":1,\"base_url\":\"https://stt.invalid/v1\","
        "\"model_id\":\"restored-stt\",\"language\":\"en\",\"silence_ms\":450,"
        "\"headers\":[{\"name\":\"Authorization\",\"value\":\"Bearer test-canary\"}]}";
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_write_raw(YKV_STT_TEST_STORE_KEY, legacy_json,
                                      strlen(legacy_json), NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, &tts_loaded, NULL));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_save_key(YKV_STT_TEST_STORE_KEY, &tts_loaded, NULL));
    char restored_raw[YKV_LLM_TEST_JSON_MAX];
    TEST_ASSERT_TRUE(ykv_llm_test_encode_json(&tts_loaded, restored_raw,
                                              sizeof(restored_raw)));
    TEST_ASSERT_NULL(strstr(restored_raw, "\"followup_ms\""));
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, &tts_loaded, NULL));
    ykv_llm_test_wipe(&tts_loaded);
    /* appcfg is untouched by test-key writes/clears. */
    memset(&app_loaded, 0, sizeof(app_loaded));
    TEST_ASSERT_EQUAL(YKV_CONFIG_STORE_OK,
                      ykv_config_store_load(&app_loaded, &app_generation, NULL));
    TEST_ASSERT_EQUAL_STRING("host-ssid", app_loaded.network.ssid);

    /* Roll back from the snapshot: tts must be recreated from raw bytes, stt
     * (which did not exist) must be cleared, llm restored to its old blob. */
    for (int i = 0; i < 3; ++i) {
        if (existed[i]) {
            TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                ykv_llm_test_store_write_raw(keys[i], snap[i], snap_len[i],
                                             NULL));
        } else {
            TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
                ykv_llm_test_store_clear_key(keys[i], NULL));
        }
    }
    ykv_llm_test_defaults(&tts_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_TTS_TEST_STORE_KEY, &tts_loaded, NULL));
    TEST_ASSERT_EQUAL_STRING("old-tts", tts_loaded.model_id);
    ykv_llm_test_wipe(&tts_loaded);
    ykv_llm_test_defaults(&tts_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_NOT_FOUND,
        ykv_llm_test_store_load_key(YKV_STT_TEST_STORE_KEY, &tts_loaded, NULL));
    ykv_llm_test_wipe(&tts_loaded);
    /* A failed testcfg erase must not affect per-key writes. */
    ykv_nvs_mock_set_fail_write_commit(1);
    ykv_llm_test_defaults(&llm_loaded);
    TEST_ASSERT_EQUAL(YKV_LLM_TEST_STORE_OK,
        ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY, &llm_loaded, NULL));
    TEST_ASSERT_EQUAL_STRING("old-llm", llm_loaded.model_id);
    ykv_llm_test_wipe(&llm_loaded);
    ykv_nvs_mock_reset_write_commits();
    ykv_nvs_mock_set_fail_write_commit(-1);

    for (int i = 0; i < 3; ++i) {
        if (snap[i] != NULL) {
            memset(snap[i], 0, snap_len[i] + 1U);
            free(snap[i]);
        }
    }
    ykv_llm_test_wipe(&old_llm);
    ykv_llm_test_wipe(&old_tts);
    ykv_llm_test_wipe(&new_stt);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_keyed_save_load_and_clear);
    RUN_TEST(test_long_prompt_roundtrip_and_oversized_record);
    RUN_TEST(test_erase_all_clears_test_namespace_only);
    RUN_TEST(test_raw_snapshot_restore_never_erases);
    puts("HOST-MOCK NVS: no physical power-cut or device acceptance");
    return UNITY_END();
}

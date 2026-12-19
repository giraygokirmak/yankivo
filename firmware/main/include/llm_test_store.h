#ifndef YANKIVO_LLM_TEST_STORE_H
#define YANKIVO_LLM_TEST_STORE_H

#include "llm_test_config.h"

typedef enum {
    YKV_LLM_TEST_STORE_OK = 0,
    YKV_LLM_TEST_STORE_NOT_FOUND,
    YKV_LLM_TEST_STORE_BAD_SCHEMA,
    YKV_LLM_TEST_STORE_IO,
    YKV_LLM_TEST_STORE_MEMORY
} ykv_llm_test_store_status_t;

/* Plaintext JSON blob in the dedicated nvs_test/testcfg NVS partition.
 * Pre-update appcfg test records are not migrated; BOOT factory reset erases
 * this partition with erase_all() alongside the main appcfg namespace. */
ykv_llm_test_store_status_t ykv_llm_test_store_load(
    ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_save(
    const ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_clear(const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_erase_all(const char **error);

/* Key-parameterized store used by the LLM (`llmtest`), TTS (`ttstest`) and
 * STT (`stttest`) test-panel records in the shared nvs_test partition. */
ykv_llm_test_store_status_t ykv_llm_test_store_load_key(
    const char *key, ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_save_key(
    const char *key, const ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_clear_key(
    const char *key, const char **error);

#endif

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

/* Plaintext JSON blob under the appcfg namespace (erased with factory reset). */
ykv_llm_test_store_status_t ykv_llm_test_store_load(
    ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_save(
    const ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_clear(const char **error);

/* Key-parameterized store used by the LLM (`llmtest`) and TTS (`ttstest`)
 * test-panel records in the same appcfg namespace. */
ykv_llm_test_store_status_t ykv_llm_test_store_load_key(
    const char *key, ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_save_key(
    const char *key, const ykv_llm_test_config_t *config, const char **error);
ykv_llm_test_store_status_t ykv_llm_test_store_clear_key(
    const char *key, const char **error);

#endif

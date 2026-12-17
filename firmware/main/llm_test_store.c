#include "llm_test_store.h"

#include "config_store.h"

#include <stdlib.h>
#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"

static void wipe(void *memory, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (length-- > 0U) *p++ = 0U;
}

static esp_err_t open_store(nvs_handle_t *handle, nvs_open_mode_t mode)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        return result;
    }
    if (result == ESP_OK) result = nvs_open(YKV_CONFIG_STORE_NAMESPACE, mode, handle);
    return result;
}

ykv_llm_test_store_status_t ykv_llm_test_store_load_key(
    const char *key, ykv_llm_test_config_t *config, const char **error)
{
    if (error != NULL) *error = NULL;
    if (key == NULL || config == NULL) return YKV_LLM_TEST_STORE_IO;
    ykv_llm_test_defaults(config);
    nvs_handle_t handle;
    esp_err_t opened = open_store(&handle, NVS_READONLY);
    if (opened == ESP_ERR_NVS_NOT_FOUND) {
        if (error != NULL) *error = "not_found";
        return YKV_LLM_TEST_STORE_NOT_FOUND;
    }
    if (opened != ESP_OK) {
        if (error != NULL) *error = "store_open";
        return (opened == ESP_ERR_NVS_NO_FREE_PAGES ||
                opened == ESP_ERR_NVS_NEW_VERSION_FOUND)
                   ? YKV_LLM_TEST_STORE_BAD_SCHEMA : YKV_LLM_TEST_STORE_IO;
    }
    size_t length = 0U;
    esp_err_t result = nvs_get_blob(handle, key, NULL, &length);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        nvs_close(handle);
        if (error != NULL) *error = "not_found";
        return YKV_LLM_TEST_STORE_NOT_FOUND;
    }
    if (result != ESP_OK || length == 0U || length > YKV_LLM_TEST_JSON_MAX) {
        nvs_close(handle);
        if (error != NULL) *error = "bad_schema";
        return YKV_LLM_TEST_STORE_BAD_SCHEMA;
    }
    char *blob = (char *)malloc(length + 1U);
    if (blob == NULL) {
        nvs_close(handle);
        if (error != NULL) *error = "memory";
        return YKV_LLM_TEST_STORE_MEMORY;
    }
    size_t actual = length;
    result = nvs_get_blob(handle, key, blob, &actual);
    nvs_close(handle);
    ykv_llm_test_config_t *candidate =
        (ykv_llm_test_config_t *)malloc(sizeof(*candidate));
    if (candidate == NULL) {
        wipe(blob, length);
        free(blob);
        if (error != NULL) *error = "memory";
        return YKV_LLM_TEST_STORE_MEMORY;
    }
    ykv_config_input_error_t input_error = {0};
    const bool parsed = result == ESP_OK && actual == length &&
        ykv_llm_test_apply_json(config, blob, length, true, candidate, &input_error) ==
            YKV_CONFIG_INPUT_OK &&
        ykv_llm_test_config_valid(candidate, true);
    wipe(blob, length);
    free(blob);
    if (!parsed) {
        ykv_llm_test_wipe(candidate);
        free(candidate);
        ykv_llm_test_defaults(config);
        if (error != NULL) *error = "bad_schema";
        return YKV_LLM_TEST_STORE_BAD_SCHEMA;
    }
    *config = *candidate;
    ykv_llm_test_wipe(candidate);
    free(candidate);
    return YKV_LLM_TEST_STORE_OK;
}

ykv_llm_test_store_status_t ykv_llm_test_store_save_key(
    const char *key, const ykv_llm_test_config_t *config, const char **error)
{
    if (error != NULL) *error = NULL;
    if (key == NULL || config == NULL || !ykv_llm_test_config_valid(config, true)) {
        if (error != NULL) *error = "invalid";
        return YKV_LLM_TEST_STORE_IO;
    }
    char *json = (char *)malloc(YKV_LLM_TEST_JSON_MAX);
    if (json == NULL) {
        if (error != NULL) *error = "memory";
        return YKV_LLM_TEST_STORE_MEMORY;
    }
    if (!ykv_llm_test_encode_json(config, json, YKV_LLM_TEST_JSON_MAX)) {
        free(json);
        if (error != NULL) *error = "serialization";
        return YKV_LLM_TEST_STORE_IO;
    }
    nvs_handle_t handle;
    esp_err_t opened = open_store(&handle, NVS_READWRITE);
    if (opened != ESP_OK) {
        wipe(json, YKV_LLM_TEST_JSON_MAX);
        free(json);
        if (error != NULL) *error = "store_open";
        return YKV_LLM_TEST_STORE_IO;
    }
    esp_err_t result = nvs_set_blob(handle, key, json, strlen(json));
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    wipe(json, YKV_LLM_TEST_JSON_MAX);
    free(json);
    if (result != ESP_OK) {
        if (error != NULL) *error = "store_write";
        return YKV_LLM_TEST_STORE_IO;
    }
    return YKV_LLM_TEST_STORE_OK;
}

ykv_llm_test_store_status_t ykv_llm_test_store_clear_key(
    const char *key, const char **error)
{
    if (error != NULL) *error = NULL;
    if (key == NULL) return YKV_LLM_TEST_STORE_IO;
    nvs_handle_t handle;
    esp_err_t opened = open_store(&handle, NVS_READWRITE);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return YKV_LLM_TEST_STORE_OK;
    if (opened != ESP_OK) {
        if (error != NULL) *error = "store_open";
        return YKV_LLM_TEST_STORE_IO;
    }
    esp_err_t result = nvs_erase_key(handle, key);
    if (result == ESP_ERR_NVS_NOT_FOUND) result = ESP_OK;
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    if (result != ESP_OK) {
        if (error != NULL) *error = "store_erase";
        return YKV_LLM_TEST_STORE_IO;
    }
    return YKV_LLM_TEST_STORE_OK;
}

ykv_llm_test_store_status_t ykv_llm_test_store_load(
    ykv_llm_test_config_t *config, const char **error)
{
    return ykv_llm_test_store_load_key(YKV_LLM_TEST_STORE_KEY, config, error);
}

ykv_llm_test_store_status_t ykv_llm_test_store_save(
    const ykv_llm_test_config_t *config, const char **error)
{
    return ykv_llm_test_store_save_key(YKV_LLM_TEST_STORE_KEY, config, error);
}

ykv_llm_test_store_status_t ykv_llm_test_store_clear(const char **error)
{
    return ykv_llm_test_store_clear_key(YKV_LLM_TEST_STORE_KEY, error);
}

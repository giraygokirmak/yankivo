#ifndef YKV_HOST_NVS_MOCK_H
#define YKV_HOST_NVS_MOCK_H
/* Keep the production NVS API signatures; do not include target spi_flash.h. */
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

/* Values and semantics match ESP-IDF v5.4.1 nvs.h; no automatic erase. */
#define ESP_ERR_NVS_BASE 0x1100
#define ESP_ERR_NVS_NOT_INITIALIZED (ESP_ERR_NVS_BASE + 0x01)
#define ESP_ERR_NVS_NOT_FOUND (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE (ESP_ERR_NVS_BASE + 0x05)
#define ESP_ERR_NVS_INVALID_LENGTH (ESP_ERR_NVS_BASE + 0x0c)
#define ESP_ERR_NVS_NO_FREE_PAGES (ESP_ERR_NVS_BASE + 0x0d)
#define ESP_ERR_NVS_NEW_VERSION_FOUND (ESP_ERR_NVS_BASE + 0x10)

typedef uint32_t nvs_handle_t;
typedef enum { NVS_READONLY = 0, NVS_READWRITE = 1 } nvs_open_mode_t;

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode,
                   nvs_handle_t *out_handle);
esp_err_t nvs_open_from_partition(const char *part_name,
                                  const char *namespace_name,
                                  nvs_open_mode_t open_mode,
                                  nvs_handle_t *out_handle);
void nvs_close(nvs_handle_t handle);
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key,
                       void *out_value, size_t *length);
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key,
                       const void *value, size_t length);
esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key);
esp_err_t nvs_erase_all(nvs_handle_t handle);
esp_err_t nvs_commit(nvs_handle_t handle);
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
esp_err_t nvs_flash_init_partition(const char *partition_label);
esp_err_t nvs_flash_erase_partition(const char *partition_label);

/* Host test controls and inspection for nvs_mock.c. */
void ykv_nvs_mock_reset(void);
void ykv_nvs_mock_set_open_result(esp_err_t result);
void ykv_nvs_mock_set_erase_partition_result(esp_err_t result);
void ykv_nvs_mock_set_fail_write_commit(int commit_number);
void ykv_nvs_mock_reset_write_commits(void);
int ykv_nvs_mock_close_count(void);
int ykv_nvs_mock_entry_find(const char *partition,
                            const char *namespace_name, const char *key);
uint8_t *ykv_nvs_mock_entry_data(int index);
size_t ykv_nvs_mock_entry_size(int index);
/* Test-only helper: replace an entry directly with raw bytes after commit. */
esp_err_t ykv_nvs_mock_entry_write(int index, const void *data, size_t size);
#endif

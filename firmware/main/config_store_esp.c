#include "config_store.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef YKV_HOST_NVS_MOCK
#include "nvs_mock.h"
#else
#include "nvs.h"
#endif
#ifndef YKV_HOST_NVS_MOCK
#include "nvs_flash.h"
#endif

/* submitted is written in full first, then the pending generation marker,
 * then active, then the final commit marker. A boot accepts only a committed
 * meta record whose generation and CRC match the active blob. A torn new
 * submission therefore cannot itself select a candidate. This is integrity
 * checking and ordered writes, not encryption, authentication or a claim of
 * atomic physical power-cut recovery.
 */
#define STORE_SCHEMA APP_CONFIG_SCHEMA_VERSION
#define STORE_COMMIT_MARKER 0x594b4334U
#define STORE_PENDING_MARKER 0U

static void clear_secret_memory(void *memory, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (length-- > 0U) *p++ = 0U;
}

static uint32_t meta_crc(const ykv_config_store_meta_t *meta)
{
    return ykv_config_store_crc32(meta, offsetof(ykv_config_store_meta_t, crc32));
}

static bool meta_valid(const ykv_config_store_meta_t *meta)
{
    return meta != NULL && meta->schema == STORE_SCHEMA &&
           meta->active_generation != 0U && meta->pending_generation == 0U &&
           meta->commit_marker == STORE_COMMIT_MARKER && meta->crc32 == meta_crc(meta);
}

static ykv_config_store_status_t status_from_esp(esp_err_t result, const char **error)
{
    if (result == ESP_OK) return YKV_CONFIG_STORE_OK;
    if (error != NULL) *error = result == ESP_ERR_NVS_NOT_FOUND ? "not_found" : "store_io";
    return result == ESP_ERR_NVS_NOT_FOUND ? YKV_CONFIG_STORE_NOT_FOUND : YKV_CONFIG_STORE_IO;
}

static esp_err_t open_store(nvs_handle_t *handle, nvs_open_mode_t mode, const char **error)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        /* Reject incompatible storage; do not silently erase or migrate it. */
        if (error != NULL) *error = "bad_schema";
        return result;
    }
    if (result == ESP_OK) result = nvs_open(YKV_CONFIG_STORE_NAMESPACE, mode, handle);
    if (result == ESP_ERR_NVS_NOT_FOUND && error != NULL) *error = "not_found";
    else if (result != ESP_OK && error != NULL) *error = "store_open";
    return result;
}

static esp_err_t read_exact_blob(nvs_handle_t handle, const char *key,
                                 void *data, size_t expected)
{
    size_t actual = expected;
    const esp_err_t result = nvs_get_blob(handle, key, data, &actual);
    return result == ESP_OK && actual == expected ? ESP_OK :
           result == ESP_OK ? ESP_ERR_INVALID_SIZE : result;
}

static ykv_config_store_status_t write_blob(nvs_handle_t handle, const char *key,
                                             const void *data, size_t length,
                                             const char **error)
{
    esp_err_t result = nvs_set_blob(handle, key, data, length);
    if (result == ESP_OK) result = nvs_commit(handle);
    if (result != ESP_OK && error != NULL) *error = "store_write";
    return status_from_esp(result, NULL);
}

static ykv_config_store_status_t write_pending(nvs_handle_t handle,
                                                ykv_config_store_meta_t *meta,
                                                uint32_t next, const char **error)
{
    meta->pending_generation = next;
    meta->commit_marker = STORE_PENDING_MARKER;
    meta->crc32 = meta_crc(meta);
    return write_blob(handle, YKV_CONFIG_STORE_META_KEY, meta, sizeof(*meta), error);
}

static ykv_config_store_status_t invalid_schema(const char *message, const char **error)
{
    if (error != NULL) *error = message;
    if (strcmp(message, "not_found") == 0) return YKV_CONFIG_STORE_NOT_FOUND;
    if (strcmp(message, "incomplete") == 0) return YKV_CONFIG_STORE_INCOMPLETE;
    return YKV_CONFIG_STORE_BAD_SCHEMA;
}

static bool active_matches_meta(const ykv_config_record_t *record,
                                const ykv_config_store_meta_t *meta)
{
    return ykv_config_record_valid(record, NULL) &&
           record->generation == meta->active_generation &&
           meta->active_crc32 == ykv_config_store_crc32(record, sizeof(*record));
}

ykv_config_store_status_t ykv_config_store_load(ykv_app_config_t *config,
                                                 uint32_t *generation, const char **error)
{
    if (error != NULL) *error = NULL;
    if (config == NULL) return YKV_CONFIG_STORE_INVALID_ARGUMENT;
    nvs_handle_t handle;
    ykv_config_record_t *record = calloc(1U, sizeof(*record));
    if (record == NULL) {
        if (error != NULL) *error = "memory";
        return YKV_CONFIG_STORE_MEMORY;
    }
    ykv_config_store_meta_t meta;
    memset(&meta, 0, sizeof(meta));
    esp_err_t result = open_store(&handle, NVS_READONLY, error);
    if (result == ESP_OK) {
        result = read_exact_blob(handle, YKV_CONFIG_STORE_META_KEY, &meta, sizeof(meta));
        if (result == ESP_OK && !meta_valid(&meta)) result = ESP_ERR_INVALID_VERSION;
        if (result == ESP_OK) {
            result = read_exact_blob(handle, YKV_CONFIG_STORE_ACTIVE_KEY,
                                     record, sizeof(*record));
        }
        nvs_close(handle);
    }
    ykv_config_store_status_t status;
    if (result != ESP_OK) {
        if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            status = invalid_schema("bad_schema", error);
        } else if (result != ESP_ERR_NVS_NOT_FOUND && result != ESP_ERR_INVALID_VERSION) {
            status = status_from_esp(result, error);
        } else {
            status = invalid_schema(result == ESP_ERR_NVS_NOT_FOUND ? "not_found" : "bad_schema", error);
        }
    } else if (!active_matches_meta(record, &meta)) {
        status = invalid_schema("bad_schema", error);
    } else {
        status = YKV_CONFIG_STORE_OK;
        memcpy(config, &record->config, sizeof(*config));
        if (generation != NULL) *generation = record->generation;
    }
    clear_secret_memory(record, sizeof(*record));
    memset(&meta, 0, sizeof(meta));
    free(record);
    return status;
}

static ykv_config_store_status_t save_common(const ykv_app_config_t *config,
                                             uint32_t *generation, const char **error,
                                             bool allow_stage)
{
    const bool config_complete = config != NULL && ykv_app_config_complete(config, NULL, 0U);
    const bool config_stage = config != NULL && ykv_app_config_wifi_ready(config);
    if (error != NULL) *error = NULL;
    if (config == NULL || (!config_complete && !(allow_stage && config_stage))) {
        if (error != NULL) *error = "incomplete";
        return YKV_CONFIG_STORE_INVALID_ARGUMENT;
    }
    nvs_handle_t handle;
    bool store_opened = false;
    ykv_config_store_meta_t meta;
    memset(&meta, 0, sizeof(meta));
    uint32_t current = 0U;
    bool fresh_store = false;
    ykv_config_record_t *record = calloc(1U, sizeof(*record));
    ykv_config_record_t *previous = calloc(1U, sizeof(*previous));
    ykv_config_store_status_t status;
    if (record == NULL || previous == NULL) {
        status = YKV_CONFIG_STORE_MEMORY;
        if (error != NULL) *error = "memory";
        goto done;
    }
    esp_err_t result = open_store(&handle, NVS_READWRITE, error);
    if (result != ESP_OK) {
        status = result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND ?
            invalid_schema("bad_schema", error) : status_from_esp(result, error);
        goto done;
    }
    store_opened = true;
    result = read_exact_blob(handle, YKV_CONFIG_STORE_META_KEY, &meta, sizeof(meta));
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        memset(&meta, 0, sizeof(meta));
        meta.schema = STORE_SCHEMA;
        fresh_store = true;
    } else if (result == ESP_OK && meta.schema != STORE_SCHEMA) {
        /* Older/unknown firmware schema: never decode, migrate or reuse its
         * records or secrets. Drop the namespace before this explicit
         * authorized provisioning save writes a fresh schema-4 generation 1. */
        result = nvs_erase_all(handle);
        if (result == ESP_OK) result = nvs_commit(handle);
        if (result != ESP_OK) {
            status = status_from_esp(result, error);
            if (error != NULL) *error = "store_erase";
            goto done;
        }
        memset(&meta, 0, sizeof(meta));
        meta.schema = STORE_SCHEMA;
        fresh_store = true;
    } else if (result == ESP_OK) {
        if (!meta_valid(&meta)) {
            status = invalid_schema("bad_schema", error);
            goto done;
        }
        current = meta.active_generation;
        result = read_exact_blob(handle, YKV_CONFIG_STORE_ACTIVE_KEY,
                                 previous, sizeof(*previous));
        if (result != ESP_OK || !active_matches_meta(previous, &meta)) {
            status = invalid_schema("bad_schema", error);
            goto done;
        }
    } else {
        status = status_from_esp(result, error);
        goto done;
    }
    if (current == UINT32_MAX) {
        /* Schema 4 does not guess ordering across wrap. Full stop plus explicit
         * factory reset is safe; no misleading newer/older comparison is made. */
        status = invalid_schema("generation_exhausted", error);
        goto done;
    }
    const uint32_t next = current + 1U;
    ykv_config_store_record_init(record, config, next, config_complete);
    if (!ykv_config_record_valid(record, error)) {
        status = invalid_schema("incomplete", error);
        goto done;
    }
    /* An I/O failure is distinct from a physical power cut. If a failure was
     * returned after active was exposed, restore the already validated previous
     * record and commit marker before closing the handle. Best-effort rollback
     * failure is explicitly reported and cannot be called a successful save. */
    status = write_blob(handle, YKV_CONFIG_STORE_SUBMITTED_KEY,
                        record, sizeof(*record), error);
    if (status == YKV_CONFIG_STORE_OK) status = write_pending(handle, &meta, next, error);
    if (status == YKV_CONFIG_STORE_OK) {
        status = write_blob(handle, YKV_CONFIG_STORE_ACTIVE_KEY,
                            record, sizeof(*record), error);
    }
    if (status == YKV_CONFIG_STORE_OK) {
        meta.active_generation = next;
        meta.pending_generation = 0U;
        meta.commit_marker = STORE_COMMIT_MARKER;
        meta.active_crc32 = ykv_config_store_crc32(record, sizeof(*record));
        meta.crc32 = meta_crc(&meta);
        status = write_blob(handle, YKV_CONFIG_STORE_META_KEY, &meta, sizeof(meta), error);
    }
    if (status != YKV_CONFIG_STORE_OK && current != 0U) {
        meta.active_generation = current;
        meta.pending_generation = 0U;
        meta.commit_marker = STORE_COMMIT_MARKER;
        meta.active_crc32 = ykv_config_store_crc32(previous, sizeof(*previous));
        meta.crc32 = meta_crc(&meta);
        const ykv_config_store_status_t restored = write_blob(
            handle, YKV_CONFIG_STORE_ACTIVE_KEY, previous, sizeof(*previous), NULL);
        const ykv_config_store_status_t restored_meta = restored == YKV_CONFIG_STORE_OK ?
            write_blob(handle, YKV_CONFIG_STORE_META_KEY, &meta, sizeof(meta), NULL) : restored;
        if (restored_meta != YKV_CONFIG_STORE_OK && error != NULL) *error = "rollback_failed";
    } else if (status != YKV_CONFIG_STORE_OK && fresh_store) {
        /* No prior committed record existed to preserve. Clear any partially
         * written pending generation so the next provisioning attempt starts
         * from the same clean first-setup state instead of rejecting itself. */
        esp_err_t erased = nvs_erase_all(handle);
        if (erased == ESP_OK) erased = nvs_commit(handle);
        if (erased != ESP_OK && error != NULL) *error = "rollback_failed";
    }

done:
    if (store_opened) nvs_close(handle);
    if (status == YKV_CONFIG_STORE_OK && generation != NULL) *generation = current + 1U;
    if (previous != NULL) {
        clear_secret_memory(previous, sizeof(*previous));
        free(previous);
    }
    if (record != NULL) {
        clear_secret_memory(record, sizeof(*record));
        free(record);
    }
    memset(&meta, 0, sizeof(meta));
    return status;
}

ykv_config_store_status_t ykv_config_store_save(const ykv_app_config_t *config,
                                                 uint32_t *generation, const char **error)
{
    return save_common(config, generation, error, false);
}

ykv_config_store_status_t ykv_config_store_save_stage(const ykv_app_config_t *config,
                                                       uint32_t *generation,
                                                       const char **error)
{
    return save_common(config, generation, error, true);
}

ykv_config_store_status_t ykv_config_store_attempt_load(
    ykv_config_attempt_t *attempt, const char **error)
{
    if (error != NULL) *error = NULL;
    if (attempt == NULL) return YKV_CONFIG_STORE_INVALID_ARGUMENT;
    nvs_handle_t handle;
    esp_err_t result = open_store(&handle, NVS_READONLY, error);
    if (result != ESP_OK) {
        return result == ESP_ERR_NVS_NOT_FOUND ? YKV_CONFIG_STORE_NOT_FOUND
                                               : (result == ESP_ERR_NVS_NO_FREE_PAGES ||
                                                  result == ESP_ERR_NVS_NEW_VERSION_FOUND
                                                      ? YKV_CONFIG_STORE_BAD_SCHEMA
                                                      : YKV_CONFIG_STORE_IO);
    }
    memset(attempt, 0, sizeof(*attempt));
    result = read_exact_blob(handle, YKV_CONFIG_STORE_ATTEMPT_KEY, attempt, sizeof(*attempt));
    nvs_close(handle);
    if (result == ESP_ERR_NVS_NOT_FOUND) return YKV_CONFIG_STORE_NOT_FOUND;
    if (result != ESP_OK || !ykv_config_attempt_valid(attempt)) {
        memset(attempt, 0, sizeof(*attempt));
        if (error != NULL) *error = "bad_schema";
        return YKV_CONFIG_STORE_BAD_SCHEMA;
    }
    return YKV_CONFIG_STORE_OK;
}

ykv_config_store_status_t ykv_config_store_attempt_save(
    uint32_t generation, bool verified, const char **error)
{
    if (error != NULL) *error = NULL;
    if (generation == 0U) {
        if (error != NULL) *error = "generation";
        return YKV_CONFIG_STORE_INVALID_ARGUMENT;
    }
    ykv_config_attempt_t attempt;
    ykv_config_attempt_init(&attempt, generation, verified);
    nvs_handle_t handle;
    const esp_err_t opened = open_store(&handle, NVS_READWRITE, error);
    if (opened != ESP_OK) {
        if (error != NULL && *error == NULL) *error = "store_open";
        return status_from_esp(opened, error);
    }
    const ykv_config_store_status_t status =
        write_blob(handle, YKV_CONFIG_STORE_ATTEMPT_KEY, &attempt, sizeof(attempt), error);
    nvs_close(handle);
    memset(&attempt, 0, sizeof(attempt));
    return status;
}

ykv_config_store_status_t ykv_config_store_clear(const char **error)
{
    if (error != NULL) *error = NULL;
    nvs_handle_t handle;
    const esp_err_t opened = open_store(&handle, NVS_READWRITE, error);
    if (opened != ESP_OK) return status_from_esp(opened, error);
    esp_err_t result = nvs_erase_all(handle);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    if (result != ESP_OK && error != NULL) *error = "store_erase";
    return status_from_esp(result, NULL);
}

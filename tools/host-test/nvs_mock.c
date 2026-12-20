/* Host-only in-memory NVS mock. It models partition/namespace scoping, blob
 * size and commit ordering/fault injection, not physical flash behavior. */
#include "nvs_mock.h"

#include <stdbool.h>
#include <string.h>

#define MOCK_LABEL_MAX 16U
#define MOCK_MAX_ENTRIES 32U
#define MOCK_MAX_BLOB 32768U
#define MOCK_MAX_HANDLES 32U

typedef struct {
    char partition[MOCK_LABEL_MAX];
    char namespace_name[MOCK_LABEL_MAX];
    char key[MOCK_LABEL_MAX];
    bool used;
    size_t size;
    uint8_t bytes[MOCK_MAX_BLOB];
} entry_t;

typedef struct {
    char partition[MOCK_LABEL_MAX];
    char namespace_name[MOCK_LABEL_MAX];
    bool used;
} handle_t;

static entry_t entries[MOCK_MAX_ENTRIES];
static entry_t staged;
static handle_t handles[MOCK_MAX_HANDLES];
static esp_err_t open_result;
static esp_err_t erase_partition_result;
static int fail_write_commit;
static int write_commits;
static int close_count;

static bool name_valid(const char *name)
{
    return name != NULL && name[0] != '\0' &&
           strlen(name) < MOCK_LABEL_MAX;
}

static bool known_partition(const char *partition)
{
    /* Mirrors firmware/partitions.csv labels used by production stores. */
    return partition != NULL &&
           (strcmp(partition, "nvs") == 0 ||
            strcmp(partition, "nvs_test") == 0);
}

static void copy_name(char destination[MOCK_LABEL_MAX], const char *source)
{
    const size_t length = strlen(source);
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static int entry_find_scoped(const char *partition, const char *namespace_name,
                             const char *key)
{
    if (!known_partition(partition) || !name_valid(namespace_name) ||
        !name_valid(key)) {
        return -1;
    }
    for (int i = 0; i < (int)MOCK_MAX_ENTRIES; ++i) {
        if (entries[i].used &&
            strcmp(entries[i].partition, partition) == 0 &&
            strcmp(entries[i].namespace_name, namespace_name) == 0 &&
            strcmp(entries[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

static handle_t *handle_find(nvs_handle_t handle)
{
    if (handle == 0U || handle > MOCK_MAX_HANDLES) return NULL;
    handle_t *item = &handles[handle - 1U];
    return item->used ? item : NULL;
}

static int handle_allocate(const char *partition, const char *namespace_name,
                           nvs_handle_t *out_handle)
{
    for (int i = 0; i < (int)MOCK_MAX_HANDLES; ++i) {
        if (!handles[i].used) {
            memset(&handles[i], 0, sizeof(handles[i]));
            copy_name(handles[i].partition, partition);
            copy_name(handles[i].namespace_name, namespace_name);
            handles[i].used = true;
            *out_handle = (nvs_handle_t)(i + 1);
            return 0;
        }
    }
    return -1;
}

void ykv_nvs_mock_reset(void)
{
    memset(entries, 0, sizeof(entries));
    memset(&staged, 0, sizeof(staged));
    memset(handles, 0, sizeof(handles));
    open_result = ESP_OK;
    erase_partition_result = ESP_OK;
    fail_write_commit = -1;
    write_commits = 0;
    close_count = 0;
}

void ykv_nvs_mock_set_open_result(esp_err_t result) { open_result = result; }
void ykv_nvs_mock_set_erase_partition_result(esp_err_t result)
{
    erase_partition_result = result;
}
void ykv_nvs_mock_set_fail_write_commit(int commit_number)
{
    fail_write_commit = commit_number;
}
void ykv_nvs_mock_reset_write_commits(void) { write_commits = 0; }
int ykv_nvs_mock_close_count(void) { return close_count; }

int ykv_nvs_mock_entry_find(const char *partition,
                            const char *namespace_name, const char *key)
{
    return entry_find_scoped(partition, namespace_name, key);
}

uint8_t *ykv_nvs_mock_entry_data(int index)
{
    if (index < 0 || index >= (int)MOCK_MAX_ENTRIES || !entries[index].used)
        return NULL;
    return entries[index].bytes;
}

size_t ykv_nvs_mock_entry_size(int index)
{
    if (index < 0 || index >= (int)MOCK_MAX_ENTRIES || !entries[index].used)
        return 0U;
    return entries[index].size;
}

esp_err_t ykv_nvs_mock_entry_write(int index, const void *data, size_t size)
{
    if (index < 0 || index >= (int)MOCK_MAX_ENTRIES || !entries[index].used ||
        (data == NULL && size != 0U) || size > MOCK_MAX_BLOB) {
        return ESP_ERR_INVALID_ARG;
    }
    entries[index].size = size;
    if (size != 0U) memcpy(entries[index].bytes, data, size);
    return ESP_OK;
}

esp_err_t nvs_flash_init(void) { return open_result; }
esp_err_t nvs_flash_erase(void) { return ESP_FAIL; }

esp_err_t nvs_flash_init_partition(const char *partition_label)
{
    if (partition_label == NULL) return ESP_ERR_INVALID_ARG;
    if (!known_partition(partition_label)) return ESP_ERR_NOT_FOUND;
    return open_result;
}

esp_err_t nvs_flash_erase_partition(const char *partition_label)
{
    if (partition_label == NULL) return ESP_ERR_INVALID_ARG;
    if (!known_partition(partition_label)) return ESP_ERR_NOT_FOUND;
    if (erase_partition_result != ESP_OK) return erase_partition_result;
    for (int i = 0; i < (int)MOCK_MAX_ENTRIES; ++i) {
        if (entries[i].used &&
            strcmp(entries[i].partition, partition_label) == 0) {
            memset(&entries[i], 0, sizeof(entries[i]));
        }
    }
    if (staged.used && strcmp(staged.partition, partition_label) == 0) {
        memset(&staged, 0, sizeof(staged));
    }
    for (int i = 0; i < (int)MOCK_MAX_HANDLES; ++i) {
        if (handles[i].used &&
            strcmp(handles[i].partition, partition_label) == 0) {
            handles[i].used = false;
        }
    }
    return ESP_OK;
}

esp_err_t nvs_open_from_partition(const char *part_name,
                                  const char *namespace_name,
                                  nvs_open_mode_t open_mode,
                                  nvs_handle_t *out_handle)
{
    (void)open_mode;
    if (!known_partition(part_name) || !name_valid(namespace_name) ||
        out_handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (open_result != ESP_OK) return open_result;
    if (handle_allocate(part_name, namespace_name, out_handle) != 0)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode,
                   nvs_handle_t *out_handle)
{
    return nvs_open_from_partition("nvs", namespace_name, open_mode,
                                   out_handle);
}

void nvs_close(nvs_handle_t handle)
{
    handle_t *item = handle_find(handle);
    if (item == NULL) return;
    item->used = false;
    ++close_count;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key,
                       void *data, size_t *size)
{
    const handle_t *item = handle_find(handle);
    if (item == NULL || size == NULL || !name_valid(key))
        return ESP_ERR_INVALID_ARG;
    const int i = entry_find_scoped(item->partition, item->namespace_name, key);
    if (i < 0) return ESP_ERR_NVS_NOT_FOUND;
    if (data != NULL && *size < entries[i].size) {
        *size = entries[i].size;
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    if (data != NULL) memcpy(data, entries[i].bytes, entries[i].size);
    *size = entries[i].size;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key,
                       const void *data, size_t size)
{
    const handle_t *item = handle_find(handle);
    if (item == NULL || !name_valid(key) ||
        (data == NULL && size != 0U) || size > MOCK_MAX_BLOB) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(&staged, 0, sizeof(staged));
    copy_name(staged.partition, item->partition);
    copy_name(staged.namespace_name, item->namespace_name);
    copy_name(staged.key, key);
    staged.used = true;
    staged.size = size;
    if (size != 0U) memcpy(staged.bytes, data, size);
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    const handle_t *item = handle_find(handle);
    if (item == NULL || !name_valid(key)) return ESP_ERR_INVALID_ARG;
    const int i = entry_find_scoped(item->partition, item->namespace_name, key);
    if (i < 0) return ESP_ERR_NVS_NOT_FOUND;
    memset(&entries[i], 0, sizeof(entries[i]));
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    (void)handle;
    if (!staged.used) return ESP_OK;
    ++write_commits;
    const bool failed = fail_write_commit == write_commits;
    if (staged.key[0] == '\0') {
        for (int i = 0; i < (int)MOCK_MAX_ENTRIES; ++i) {
            if (entries[i].used &&
                strcmp(entries[i].partition, staged.partition) == 0 &&
                strcmp(entries[i].namespace_name,
                       staged.namespace_name) == 0) {
                memset(&entries[i], 0, sizeof(entries[i]));
            }
        }
        memset(&staged, 0, sizeof(staged));
        return failed ? ESP_FAIL : ESP_OK;
    }
    int i = entry_find_scoped(staged.partition, staged.namespace_name,
                              staged.key);
    if (i < 0) {
        for (i = 0; i < (int)MOCK_MAX_ENTRIES && entries[i].used; ++i) {}
        if (i == (int)MOCK_MAX_ENTRIES) {
            return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
        }
    }
    /* Worst case for the production error path: report I/O failure only after
     * the new value became visible. It must restore an older committed value,
     * not rely on an optimistic failed-write-means-no-change mock.
     * This is still an in-memory mock, not a physical power-cut simulation. */
    entries[i] = staged;
    memset(&staged, 0, sizeof(staged));
    return failed ? ESP_FAIL : ESP_OK;
}

esp_err_t nvs_erase_all(nvs_handle_t handle)
{
    const handle_t *item = handle_find(handle);
    if (item == NULL) return ESP_ERR_INVALID_ARG;
    memset(&staged, 0, sizeof(staged));
    copy_name(staged.partition, item->partition);
    copy_name(staged.namespace_name, item->namespace_name);
    staged.used = true;
    staged.key[0] = '\0';
    return ESP_OK;
}

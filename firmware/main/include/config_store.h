#ifndef YANKIVO_CONFIG_STORE_H
#define YANKIVO_CONFIG_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YKV_CONFIG_STORE_NAMESPACE "appcfg"
#define YKV_CONFIG_STORE_SUBMITTED_KEY "submitted"
#define YKV_CONFIG_STORE_ACTIVE_KEY "active"
#define YKV_CONFIG_STORE_META_KEY "meta"
#define YKV_CONFIG_STORE_ATTEMPT_KEY "attempt"

typedef enum {
    YKV_CONFIG_STORE_OK = 0,
    YKV_CONFIG_STORE_NOT_FOUND,
    YKV_CONFIG_STORE_INVALID_ARGUMENT,
    YKV_CONFIG_STORE_BAD_SCHEMA,
    YKV_CONFIG_STORE_INCOMPLETE,
    YKV_CONFIG_STORE_IO,
    YKV_CONFIG_STORE_MEMORY
} ykv_config_store_status_t;

/* Device-local fixed-width little-endian representation. The host test checks
 * a valid round trip and corruption rejection, not cross-CPU migration. CRC is
 * integrity detection, not encryption. Secrets are plain NVS in Phase 1.
 * Records and this metadata are never public HTTP representations.
 */
typedef struct {
    uint32_t schema;
    uint32_t version;
    uint32_t generation;
    uint32_t payload_bytes;
    uint32_t payload_crc32;
    uint32_t complete;
    ykv_app_config_t config;
} ykv_config_record_t;

typedef struct {
    uint32_t schema;
    uint32_t active_generation;
    uint32_t pending_generation;
    uint32_t commit_marker;
    uint32_t active_crc32;
    uint32_t crc32;
} ykv_config_store_meta_t;

/* Boot-time Wi-Fi join verification marker. It is stored separately from the
 * configuration record and is erased with the same appcfg namespace on factory
 * reset. A missing, corrupt or generation-mismatched marker is treated as
 * unverified so recovery AP behaviour fails safe. */
typedef struct {
    uint32_t schema;
    uint32_t version;
    uint32_t generation;
    uint32_t verified;
    uint32_t crc32;
} ykv_config_attempt_t;

uint32_t ykv_config_store_crc32(const void *data, size_t length);

void ykv_config_attempt_init(ykv_config_attempt_t *attempt,
                             uint32_t generation, bool verified);
bool ykv_config_attempt_valid(const ykv_config_attempt_t *attempt);
bool ykv_config_attempt_matches(const ykv_config_attempt_t *attempt,
                                uint32_t generation, bool *verified);

void ykv_config_store_record_init(ykv_config_record_t *record,
                                  const ykv_app_config_t *config,
                                   uint32_t generation, bool complete);

bool ykv_config_record_valid(const ykv_config_record_t *record,
                             const char **reason);

size_t ykv_config_record_encoded_size(void);

bool ykv_config_record_encode(const ykv_config_record_t *record, uint8_t *output,
                              size_t output_capacity, size_t *output_length);

bool ykv_config_record_decode(ykv_config_record_t *record, const uint8_t *input,
                              size_t input_length);

/* The portal serializes calls. Submit -> pending marker -> exactly matching
 * active generation -> final meta/active commit. Boot never selects a pending
 * candidate. A valid last active blob survives an interrupted new submission.
 * No old OpenClaw, schema-1/2/3, or per-key config migration is performed:
 * old schema records never load and their secrets are never decoded. An
 * explicit provisioning save replaces an incompatible-schema appcfg store
 * with a fresh schema-4 generation 1; corrupt current-schema data still fails
 * closed rather than being overwritten.
 */
ykv_config_store_status_t ykv_config_store_load(ykv_app_config_t *config,
                                                uint32_t *generation,
                                                const char **error);

ykv_config_store_status_t ykv_config_store_save(
    const ykv_app_config_t *config, uint32_t *generation, const char **error);

/* Saves either a complete schema-4 config or a Wi-Fi-only provisioning-stage
 * config (complete=false, wifi_ready=true). A record marked complete still
 * requires every service field. */
ykv_config_store_status_t ykv_config_store_save_stage(
    const ykv_app_config_t *config, uint32_t *generation, const char **error);

ykv_config_store_status_t ykv_config_store_attempt_load(
    ykv_config_attempt_t *attempt, const char **error);
ykv_config_store_status_t ykv_config_store_attempt_save(
    uint32_t generation, bool verified, const char **error);

ykv_config_store_status_t ykv_config_store_clear(const char **error);

#ifdef __cplusplus
}
#endif
#endif

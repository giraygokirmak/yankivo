#include "config_store.h"

#include <string.h>

/* CRC-32/ISO-HDLC, reflected x^32+x^26+x^23+x^22+x^16+x^12+x^11+x^10+x^8+
 * x^7+x^5+x^4+x^2+x+1. The check string 123456789 is cbf43926.
 */
uint32_t ykv_config_store_crc32(const void *data, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = UINT32_MAX;
    if (bytes == NULL) {
        return 0U;
    }
    for (size_t i = 0; i < length; ++i) {
        crc ^= (uint32_t)bytes[i];
        for (unsigned bit = 0; bit < 8U; ++bit) {
            const uint32_t mask = (uint32_t)(0U - (crc & 1U));
            crc = (crc >> 1) ^ (0xedb88320U & mask);
        }
    }
    return ~crc;
}

void ykv_config_store_record_init(ykv_config_record_t *record,
                                 const ykv_app_config_t *config,
                                 uint32_t generation, bool complete)
{
    if (record == NULL || config == NULL) {
        return;
    }
    memset(record, 0, sizeof(*record));
    record->schema = APP_CONFIG_SCHEMA_VERSION;
    record->version = APP_CONFIG_SCHEMA_VERSION;
    record->generation = generation;
    record->payload_bytes = (uint32_t)sizeof(record->config);
    record->complete = complete ? 1U : 0U;
    memcpy(&record->config, config, sizeof(record->config));
    record->config.version = APP_CONFIG_SCHEMA_VERSION;
    record->config.complete = complete;
    record->payload_crc32 = ykv_config_store_crc32(&record->config,
                                                   sizeof(record->config));
}

static uint32_t attempt_crc32(const ykv_config_attempt_t *attempt)
{
    return ykv_config_store_crc32(attempt, offsetof(ykv_config_attempt_t, crc32));
}

void ykv_config_attempt_init(ykv_config_attempt_t *attempt,
                             uint32_t generation, bool verified)
{
    if (attempt == NULL) {
        return;
    }
    memset(attempt, 0, sizeof(*attempt));
    attempt->schema = APP_CONFIG_SCHEMA_VERSION;
    attempt->version = APP_CONFIG_SCHEMA_VERSION;
    attempt->generation = generation;
    attempt->verified = verified ? 1U : 0U;
    attempt->crc32 = attempt_crc32(attempt);
}

bool ykv_config_attempt_valid(const ykv_config_attempt_t *attempt)
{
    return attempt != NULL &&
           attempt->schema == APP_CONFIG_SCHEMA_VERSION &&
           attempt->version == APP_CONFIG_SCHEMA_VERSION &&
           (attempt->verified == 0U || attempt->verified == 1U) &&
           attempt->crc32 == attempt_crc32(attempt);
}

bool ykv_config_attempt_matches(const ykv_config_attempt_t *attempt,
                                uint32_t generation, bool *verified)
{
    if (!ykv_config_attempt_valid(attempt) || attempt->generation != generation) {
        if (verified != NULL) {
            *verified = false;
        }
        return false;
    }
    if (verified != NULL) {
        *verified = attempt->verified != 0U;
    }
    return true;
}

bool ykv_config_record_valid(const ykv_config_record_t *record,
                            const char **reason)
{
    if (reason != NULL) {
        *reason = "bad_schema";
    }
    if (record == NULL || record->schema != APP_CONFIG_SCHEMA_VERSION ||
        record->version != APP_CONFIG_SCHEMA_VERSION ||
        record->payload_bytes != sizeof(record->config) ||
        (record->complete != 0U && record->complete != 1U) ||
        record->config.version != APP_CONFIG_SCHEMA_VERSION ||
        record->config.complete != (record->complete != 0U) ||
        record->payload_crc32 != ykv_config_store_crc32(&record->config,
                                                        sizeof(record->config))) {
        return false;
    }
    if (record->complete != 0U) {
        if (!ykv_app_config_complete(&record->config, NULL, 0U)) {
            if (reason != NULL) {
                *reason = "incomplete";
            }
            return false;
        }
    } else if (!ykv_app_config_wifi_ready(&record->config)) {
        /* A provisioning-stage record must at least carry valid Wi-Fi
         * settings; the conversation path stays closed until complete=true. */
        if (reason != NULL) {
            *reason = "incomplete";
        }
        return false;
    }
    if (reason != NULL) {
        *reason = "ok";
    }
    return true;
}

size_t ykv_config_record_encoded_size(void)
{
    return sizeof(ykv_config_record_t);
}

bool ykv_config_record_encode(const ykv_config_record_t *record, uint8_t *output,
                              size_t output_capacity, size_t *output_length)
{
    if (record == NULL || output == NULL || output_length == NULL ||
        output_capacity < sizeof(*record)) {
        return false;
    }
    /* ESP-IDF's storage is explicitly device-local and little-endian. Byte-copy
     * avoids any pointer to an unaligned value. No GET serializer uses this. */
    memcpy(output, record, sizeof(*record));
    *output_length = sizeof(*record);
    return true;
}

bool ykv_config_record_decode(ykv_config_record_t *record, const uint8_t *input,
                              size_t input_length)
{
    if (record == NULL || input == NULL || input_length != sizeof(*record)) {
        return false;
    }
    memcpy(record, input, sizeof(*record));
    return true;
}

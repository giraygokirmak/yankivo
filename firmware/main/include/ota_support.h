#ifndef YANKIVO_OTA_SUPPORT_H
#define YANKIVO_OTA_SUPPORT_H

/* Host-testable pure helpers for the portal OTA upload and status view. They
 * do not touch flash or ESP-IDF OTA APIs. */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Upload Content-Type must be application/octet-stream, optionally followed
 * by parameters separated by ';' or whitespace. */
bool ykv_ota_content_type_valid(const char *content_type);

/* A firmware upload must be non-empty and fit the passive OTA slot. */
bool ykv_ota_image_size_valid(size_t content_length, size_t partition_size);

/* Names for esp_ota_img_states_t numeric values (no IDF header needed). */
const char *ykv_ota_state_name(unsigned state);

/* status JSON for GET /api/ota/status. slot/version/next_slot/state and
 * last_invalid may be NULL; strings are already identifier-safe. */
bool ykv_ota_status_json(char *output, size_t output_size,
                         const char *slot, const char *version,
                         const char *next_slot, size_t slot_size,
                         const char *state, bool pending_verify,
                         bool rollback_possible, const char *last_invalid);

#ifdef __cplusplus
}
#endif
#endif

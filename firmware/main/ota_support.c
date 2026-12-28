#include "ota_support.h"

#include <stdio.h>
#include <string.h>

bool ykv_ota_content_type_valid(const char *content_type)
{
    static const char expected[] = "application/octet-stream";
    if (content_type == NULL) return false;
    const size_t length = sizeof(expected) - 1U;
    if (strncmp(content_type, expected, length) != 0) return false;
    const char extra = content_type[length];
    return extra == '\0' || extra == ';' || extra == ' ' || extra == '\t';
}

bool ykv_ota_image_size_valid(size_t content_length, size_t partition_size)
{
    return content_length > 0U && partition_size > 0U &&
           content_length <= partition_size;
}

const char *ykv_ota_state_name(unsigned state)
{
    switch (state) {
    case 0U: return "new";
    case 1U: return "pending_verify";
    case 2U: return "valid";
    case 3U: return "invalid";
    case 4U: return "aborted";
    default: return "undefined";
    }
}

bool ykv_ota_status_json(char *output, size_t output_size,
                         const char *slot, const char *version,
                         const char *next_slot, size_t slot_size,
                         const char *state, bool pending_verify,
                         bool rollback_possible, const char *last_invalid)
{
    if (output == NULL || output_size == 0U) return false;
    const int written = snprintf(
        output, output_size,
        "{\"slot\":\"%s\",\"version\":\"%s\",\"next_slot\":\"%s\","
        "\"slot_size\":%lu,\"state\":\"%s\",\"pending_verify\":%s,"
        "\"rollback_possible\":%s,\"last_invalid\":%s%s%s}",
        slot != NULL ? slot : "none",
        version != NULL ? version : "",
        next_slot != NULL ? next_slot : "none",
        (unsigned long)slot_size,
        state != NULL ? state : "undefined",
        pending_verify ? "true" : "false",
        rollback_possible ? "true" : "false",
        last_invalid != NULL ? "\"" : "",
        last_invalid != NULL ? last_invalid : "null",
        last_invalid != NULL ? "\"" : "");
    return written > 0 && (size_t)written < output_size;
}

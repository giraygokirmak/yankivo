#include "app_config.h"
#include "wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_CONFIG_JSON_MEMBERS 64U
#define APP_CONFIG_JSON_GROUPS 8U
#define APP_CONFIG_JSON_GROUP_MAX 20U
#define APP_CONFIG_JSON_NAME_MAX 32U
#define APP_CONFIG_JSON_VALUE_MAX 512U

typedef enum {
    JSON_STRING = 0,
    JSON_NUMBER,
    JSON_TRUE,
    JSON_FALSE,
    JSON_NULL
} json_kind_t;

typedef struct {
    char group[APP_CONFIG_JSON_GROUP_MAX];
    char name[APP_CONFIG_JSON_NAME_MAX];
    json_kind_t kind;
    char value[APP_CONFIG_JSON_VALUE_MAX];
    size_t length;
} json_member_t;

typedef struct {
    json_member_t members[APP_CONFIG_JSON_MEMBERS];
    size_t count;
    char groups[APP_CONFIG_JSON_GROUPS][APP_CONFIG_JSON_GROUP_MAX];
    size_t group_count;
    bool schema_seen;
    json_kind_t schema_kind;
    char schema_value[APP_CONFIG_JSON_VALUE_MAX];
    size_t schema_length;
} json_members_t;

typedef struct {
    const char *text;
    size_t length;
    size_t offset;
} json_cursor_t;

static void wipe(char *memory, size_t size)
{
    if (memory != NULL) {
        volatile char *p = (volatile char *)memory;
        while (size-- > 0U) {
            *p++ = 0;
        }
    }
}

static void wipe_bytes(void *memory, size_t size)
{
    if (memory != NULL) {
        volatile unsigned char *p = (volatile unsigned char *)memory;
        while (size-- > 0U) {
            *p++ = 0U;
        }
    }
}

static void json_skip_space(json_cursor_t *cursor)
{
    while (cursor->offset < cursor->length) {
        const char c = cursor->text[cursor->offset];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            break;
        }
        ++cursor->offset;
    }
}

static bool json_expect(json_cursor_t *cursor, char expected)
{
    json_skip_space(cursor);
    if (cursor->offset >= cursor->length || cursor->text[cursor->offset] != expected) {
        return false;
    }
    ++cursor->offset;
    return true;
}

static int json_hex(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool json_read_hex4(json_cursor_t *cursor, unsigned *value)
{
    if (cursor->length - cursor->offset < 4U) {
        return false;
    }
    unsigned out = 0U;
    for (size_t i = 0; i < 4U; ++i) {
        const int digit = json_hex(cursor->text[cursor->offset + i]);
        if (digit < 0) {
            return false;
        }
        out = (out << 4) | (unsigned)digit;
    }
    cursor->offset += 4U;
    *value = out;
    return true;
}

static bool json_append_utf8(char *out, size_t capacity, size_t *used, unsigned codepoint)
{
    char bytes[4];
    size_t count;
    if (codepoint <= 0x7fU) {
        bytes[0] = (char)codepoint;
        count = 1U;
    } else if (codepoint <= 0x7ffU) {
        bytes[0] = (char)(0xc0U | (codepoint >> 6));
        bytes[1] = (char)(0x80U | (codepoint & 0x3fU));
        count = 2U;
    } else if (codepoint <= 0xffffU) {
        bytes[0] = (char)(0xe0U | (codepoint >> 12));
        bytes[1] = (char)(0x80U | ((codepoint >> 6) & 0x3fU));
        bytes[2] = (char)(0x80U | (codepoint & 0x3fU));
        count = 3U;
    } else if (codepoint <= 0x10ffffU) {
        bytes[0] = (char)(0xf0U | (codepoint >> 18));
        bytes[1] = (char)(0x80U | ((codepoint >> 12) & 0x3fU));
        bytes[2] = (char)(0x80U | ((codepoint >> 6) & 0x3fU));
        bytes[3] = (char)(0x80U | (codepoint & 0x3fU));
        count = 4U;
    } else {
        return false;
    }
    if (capacity - *used <= count) {
        return false;
    }
    memcpy(out + *used, bytes, count);
    *used += count;
    out[*used] = '\0';
    return true;
}

/* Strict JSON string. Escaped NUL and lone surrogates are rejected: every
 * accepted value must remain a C string with no invisible truncation point. */
static bool json_parse_string(json_cursor_t *cursor, char *out, size_t capacity,
                              size_t *out_length)
{
    size_t used = 0U;
    if (out == NULL || capacity == 0U) {
        return false;
    }
    out[0] = '\0';
    json_skip_space(cursor);
    if (cursor->offset >= cursor->length || cursor->text[cursor->offset] != '"') {
        return false;
    }
    ++cursor->offset;
    while (cursor->offset < cursor->length) {
        const unsigned char c = (unsigned char)cursor->text[cursor->offset++];
        if (c == '"') {
            if (out_length != NULL) {
                *out_length = used;
            }
            return true;
        }
        if (c < 0x20U) {
            return false;
        }
        if (c != '\\') {
            if (capacity - used <= 1U) {
                return false;
            }
            out[used++] = (char)c;
            out[used] = '\0';
            continue;
        }
        if (cursor->offset >= cursor->length) {
            return false;
        }
        const char escaped = cursor->text[cursor->offset++];
        char decoded;
        switch (escaped) {
        case '"': decoded = '"'; break;
        case '\\': decoded = '\\'; break;
        case '/': decoded = '/'; break;
        case 'b': decoded = '\b'; break;
        case 'f': decoded = '\f'; break;
        case 'n': decoded = '\n'; break;
        case 'r': decoded = '\r'; break;
        case 't': decoded = '\t'; break;
        case 'u': {
            unsigned codepoint;
            if (!json_read_hex4(cursor, &codepoint) || codepoint == 0U) {
                return false;
            }
            if (codepoint >= 0xd800U && codepoint <= 0xdbffU) {
                unsigned low;
                if (cursor->length - cursor->offset < 6U ||
                    cursor->text[cursor->offset] != '\\' ||
                    cursor->text[cursor->offset + 1U] != 'u') {
                    return false;
                }
                cursor->offset += 2U;
                if (!json_read_hex4(cursor, &low) || low < 0xdc00U || low > 0xdfffU) {
                    return false;
                }
                codepoint = 0x10000U + ((codepoint - 0xd800U) << 10) + (low - 0xdc00U);
            } else if (codepoint >= 0xdc00U && codepoint <= 0xdfffU) {
                return false;
            }
            if (!json_append_utf8(out, capacity, &used, codepoint)) {
                return false;
            }
            continue;
        }
        default:
            return false;
        }
        if (capacity - used <= 1U) {
            return false;
        }
        out[used++] = decoded;
        out[used] = '\0';
    }
    return false;
}

static bool json_parse_number(json_cursor_t *cursor, char *out, size_t capacity,
                              size_t *out_length)
{
    size_t used = 0U;
    json_skip_space(cursor);
    if (cursor->offset >= cursor->length ||
        cursor->text[cursor->offset] < '0' || cursor->text[cursor->offset] > '9') {
        return false;
    }
    if (cursor->text[cursor->offset] == '0' && cursor->offset + 1U < cursor->length &&
        cursor->text[cursor->offset + 1U] >= '0' && cursor->text[cursor->offset + 1U] <= '9') {
        return false;
    }
    while (cursor->offset < cursor->length) {
        const char c = cursor->text[cursor->offset];
        if (c < '0' || c > '9') {
            break;
        }
        if (used + 1U >= capacity) {
            return false;
        }
        out[used++] = c;
        ++cursor->offset;
    }
    out[used] = '\0';
    if (out_length != NULL) {
        *out_length = used;
    }
    return used > 0U;
}

static bool json_parse_key(json_cursor_t *cursor, char *out, size_t capacity)
{
    size_t length;
    return json_parse_string(cursor, out, capacity, &length) && length > 0U;
}

static bool json_match_word(json_cursor_t *cursor, const char *word, json_kind_t kind,
                            json_member_t *member)
{
    const size_t length = strlen(word);
    if (cursor->length - cursor->offset < length ||
        memcmp(cursor->text + cursor->offset, word, length) != 0) {
        return false;
    }
    /* A keyword must not be a prefix of a longer invalid token. */
    if (cursor->offset + length < cursor->length) {
        const char next = cursor->text[cursor->offset + length];
        if ((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') ||
            (next >= '0' && next <= '9') || next == '_') {
            return false;
        }
    }
    cursor->offset += length;
    member->kind = kind;
    member->value[0] = '\0';
    member->length = 0U;
    return true;
}

static bool json_parse_scalar(json_cursor_t *cursor, json_member_t *member)
{
    json_skip_space(cursor);
    if (cursor->offset >= cursor->length) {
        return false;
    }
    const char c = cursor->text[cursor->offset];
    if (c == '"') {
        member->kind = JSON_STRING;
        return json_parse_string(cursor, member->value, sizeof(member->value),
                                 &member->length);
    }
    if (c >= '0' && c <= '9') {
        member->kind = JSON_NUMBER;
        return json_parse_number(cursor, member->value, sizeof(member->value),
                                 &member->length);
    }
    if (json_match_word(cursor, "true", JSON_TRUE, member) ||
        json_match_word(cursor, "false", JSON_FALSE, member) ||
        json_match_word(cursor, "null", JSON_NULL, member)) {
        return true;
    }
    return false;
}

static bool json_name_reserved(const char *group, const char *name)
{
    return strcmp(group, "cfg") == 0 || strcmp(name, "version") == 0 ||
           strcmp(name, "complete") == 0 || strcmp(name, "schema") == 0 ||
           strcmp(name, "missing") == 0 || strcmp(name, "password_configured") == 0 ||
           strcmp(name, "headers_configured") == 0 ||
           strcmp(name, "authorization_value") == 0;
}

/* One-level object of groups; every member is a scalar. The backup/restore
 * document adds one top-level scalar member, "schema":4. Duplicate group,
 * member and schema names are rejected after JSON unescaping. */
static bool json_parse_document(const char *text, size_t length, json_members_t *members)
{
    json_cursor_t cursor = { text, length, 0U };
    memset(members, 0, sizeof(*members));
    json_skip_space(&cursor);
    if (cursor.offset >= cursor.length || cursor.text[cursor.offset] != '{') {
        return false;
    }
    ++cursor.offset;
    json_skip_space(&cursor);
    if (cursor.offset < cursor.length && cursor.text[cursor.offset] == '}') {
        ++cursor.offset;
        json_skip_space(&cursor);
        return cursor.offset == cursor.length;
    }
    for (;;) {
        char key[APP_CONFIG_JSON_GROUP_MAX];
        if (!json_parse_key(&cursor, key, sizeof(key)) || !json_expect(&cursor, ':')) {
            return false;
        }
        if (strcmp(key, "schema") == 0) {
            json_member_t scalar;
            if (members->schema_seen) {
                return false;
            }
            memset(&scalar, 0, sizeof(scalar));
            if (!json_parse_scalar(&cursor, &scalar)) {
                return false;
            }
            members->schema_seen = true;
            members->schema_kind = scalar.kind;
            members->schema_length = scalar.length;
            memcpy(members->schema_value, scalar.value, scalar.length + 1U);
        } else {
            if (strcmp(key, "cfg") == 0 || !json_expect(&cursor, '{')) {
                return false;
            }
            bool known_group = false;
            for (size_t i = 0; i < members->group_count; ++i) {
                if (strcmp(members->groups[i], key) == 0) {
                    known_group = true;
                    break;
                }
            }
            if (!known_group) {
                if (members->group_count >= APP_CONFIG_JSON_GROUPS) {
                    return false;
                }
                memcpy(members->groups[members->group_count], key, strlen(key) + 1U);
                ++members->group_count;
            }
            json_skip_space(&cursor);
            if (cursor.offset < cursor.length && cursor.text[cursor.offset] == '}') {
                ++cursor.offset;
            } else {
                for (;;) {
                    json_member_t *member;
                    if (members->count >= APP_CONFIG_JSON_MEMBERS) {
                        return false;
                    }
                    member = &members->members[members->count];
                    memset(member, 0, sizeof(*member));
                    memcpy(member->group, key, strlen(key) + 1U);
                    if (!json_parse_key(&cursor, member->name, sizeof(member->name)) ||
                        !json_expect(&cursor, ':') || !json_parse_scalar(&cursor, member)) {
                        return false;
                    }
                    if (json_name_reserved(member->group, member->name)) {
                        return false;
                    }
                    for (size_t i = 0; i < members->count; ++i) {
                        if (strcmp(members->members[i].group, member->group) == 0 &&
                            strcmp(members->members[i].name, member->name) == 0) {
                            return false;
                        }
                    }
                    ++members->count;
                    json_skip_space(&cursor);
                    if (cursor.offset < cursor.length && cursor.text[cursor.offset] == ',') {
                        ++cursor.offset;
                        continue;
                    }
                    if (cursor.offset < cursor.length && cursor.text[cursor.offset] == '}') {
                        ++cursor.offset;
                        break;
                    }
                    return false;
                }
            }
        }
        json_skip_space(&cursor);
        if (cursor.offset < cursor.length && cursor.text[cursor.offset] == ',') {
            ++cursor.offset;
            continue;
        }
        if (cursor.offset < cursor.length && cursor.text[cursor.offset] == '}') {
            ++cursor.offset;
            break;
        }
        return false;
    }
    json_skip_space(&cursor);
    return cursor.offset == cursor.length;
}

static bool json_schema_valid(const json_members_t *members)
{
    if (!members->schema_seen) {
        return true;
    }
    return members->schema_kind == JSON_NUMBER &&
           strcmp(members->schema_value, "4") == 0;
}

static bool json_groups_known(const json_members_t *members, bool wifi_only)
{
    for (size_t i = 0; i < members->group_count; ++i) {
        const char *group = members->groups[i];
        const bool known = strcmp(group, "wifi") == 0 ||
                           (!wifi_only && (strcmp(group, "stt") == 0 ||
                                          strcmp(group, "llm") == 0 ||
                                          strcmp(group, "tts") == 0));
        if (!known) {
            return false;
        }
    }
    return true;
}

static const json_member_t *json_find(const json_members_t *members,
                                      const char *group, const char *name)
{
    for (size_t i = 0; i < members->count; ++i) {
        if (strcmp(members->members[i].group, group) == 0 &&
            strcmp(members->members[i].name, name) == 0) {
            return &members->members[i];
        }
    }
    return NULL;
}

static bool url_host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.';
}

static bool url_parse_ipv4(const char *host, size_t length)
{
    size_t part = 0U;
    unsigned octet = 0U;
    bool digit = false;
    for (size_t i = 0; i < length; ++i) {
        if (host[i] == '.') {
            if (!digit || part >= 3U) {
                return false;
            }
            ++part;
            octet = 0U;
            digit = false;
            continue;
        }
        if (host[i] < '0' || host[i] > '9') {
            return false;
        }
        octet = octet * 10U + (unsigned)(host[i] - '0');
        if (octet > 255U) {
            return false;
        }
        digit = true;
    }
    return part == 3U && digit;
}

bool ykv_config_valid_base_url(const char *base_url, bool allow_insecure_http)
{
    static const char https[] = "https://";
    static const char http[] = "http://";
    const char *prefix;
    size_t prefix_length;
    (void)allow_insecure_http;
    if (base_url == NULL) {
        return false;
    }
    if (memcmp(base_url, https, sizeof(https) - 1U) == 0) {
        prefix = https;
        prefix_length = sizeof(https) - 1U;
    } else if (memcmp(base_url, http, sizeof(http) - 1U) == 0) {
        prefix = http;
        prefix_length = sizeof(http) - 1U;
    } else {
        return false;
    }
    (void)prefix;
    const size_t length = strlen(base_url);
    if (length <= prefix_length || length > APP_CONFIG_BASE_URL_MAX) {
        return false;
    }
    const char *host = base_url + prefix_length;
    const size_t remaining = length - prefix_length;
    const char *path = NULL;
    for (size_t i = 0; i < remaining; ++i) {
        if (host[i] == '/') {
            path = host + i;
            break;
        }
    }
    if (path == NULL || strcmp(path, "/v1") != 0) {
        return false;
    }
    const size_t host_and_port = (size_t)(path - host);
    size_t name_length = host_and_port;
    const char *colon = NULL;
    for (size_t i = 0; i < host_and_port; ++i) {
        if (host[i] == ':') {
            if (colon != NULL) {
                return false;
            }
            colon = host + i;
        } else if (host[i] == '@' || host[i] == '?' || host[i] == '#' ||
                   host[i] == '\\' || host[i] == '%' || (unsigned char)host[i] < 0x21U ||
                   (unsigned char)host[i] > 0x7eU) {
            return false;
        }
    }
    if (colon != NULL) {
        name_length = (size_t)(colon - host);
        const char *port = colon + 1;
        const size_t port_length = host_and_port - name_length - 1U;
        if (port_length == 0U || port_length > 5U) {
            return false;
        }
        unsigned value = 0U;
        for (size_t i = 0; i < port_length; ++i) {
            if (port[i] < '0' || port[i] > '9') {
                return false;
            }
            value = value * 10U + (unsigned)(port[i] - '0');
        }
        if (value == 0U || value > 65535U) {
            return false;
        }
    }
    if (name_length == 0U || name_length > 253U) {
        return false;
    }
    for (size_t i = 0; i < name_length; ++i) {
        if (!url_host_char(host[i])) {
            return false;
        }
    }
    if (host[0] == '.' || host[name_length - 1U] == '.') {
        return false;
    }
    bool all_numeric_or_dot = true;
    size_t label_start = 0U;
    for (size_t i = 0; i <= name_length; ++i) {
        if (i == name_length || host[i] == '.') {
            const size_t label_length = i - label_start;
            if (label_length == 0U || label_length > 63U) {
                return false;
            }
            if (host[label_start] == '-' || host[i - 1U] == '-') {
                return false;
            }
            label_start = i + 1U;
        } else if (host[i] < '0' || host[i] > '9') {
            all_numeric_or_dot = false;
        }
    }
    if (all_numeric_or_dot) {
        return url_parse_ipv4(host, name_length);
    }
    return true;
}

/* Accepts one complete header line: "Authorization: <value>". The retained
 * value excludes the name. No second header, continuation, CR/LF or tab is
 * accepted, and the value is never echoed by callers. */
bool ykv_config_parse_authorization_header(const char *header,
                                           char *authorization_value,
                                           size_t value_size)
{
    static const char name[] = "Authorization:";
    char parsed[APP_CONFIG_AUTH_VALUE_MAX + 1U];
    if (header == NULL || authorization_value == NULL || value_size == 0U) {
        return false;
    }
    authorization_value[0] = '\0';
    const size_t length = strlen(header);
    if (length <= sizeof(name) - 1U || length > APP_CONFIG_AUTH_HEADER_MAX) {
        return false;
    }
    if (memcmp(header, name, sizeof(name) - 1U) != 0) {
        return false;
    }
    const char *value = header + sizeof(name) - 1U;
    if (*value != ' ') {
        return false;
    }
    while (*value == ' ') {
        ++value;
    }
    const size_t value_length = strlen(value);
    if (value_length == 0U || value_length > APP_CONFIG_AUTH_VALUE_MAX ||
        value_length >= value_size) {
        return false;
    }
    bool non_space = false;
    size_t used = 0U;
    for (size_t i = 0; i < value_length; ++i) {
        const unsigned char c = (unsigned char)value[i];
        if (c < 0x20U || c > 0x7eU) {
            wipe(parsed, sizeof(parsed));
            return false;
        }
        if (c != ' ') {
            non_space = true;
        }
        parsed[used++] = (char)c;
    }
    if (!non_space || value[value_length - 1U] == ' ') {
        wipe(parsed, sizeof(parsed));
        return false;
    }
    parsed[used] = '\0';
    memcpy(authorization_value, parsed, used + 1U);
    wipe(parsed, sizeof(parsed));
    return true;
}

void ykv_app_config_defaults(ykv_app_config_t *config)
{
    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    config->version = APP_CONFIG_SCHEMA_VERSION;
    config->stt.timeout_s = 30U;
    config->stt_max_upload_bytes = APP_CONFIG_STT_UPLOAD_DEFAULT;
    memcpy(config->language, "tr", 3U);
    config->llm.timeout_s = 30U;
    config->tts.timeout_s = 30U;
    config->tts_speed_x100 = 100U;
}

static bool config_number(const json_member_t *member, uint32_t minimum,
                          uint32_t maximum, uint32_t *value)
{
    if (member == NULL || member->kind != JSON_NUMBER || value == NULL ||
        member->length == 0U) {
        return false;
    }
    uint32_t parsed = 0U;
    for (size_t i = 0; i < member->length; ++i) {
        const unsigned digit = (unsigned)(member->value[i] - '0');
        if (parsed > (UINT32_MAX - digit) / 10U) {
            return false;
        }
        parsed = parsed * 10U + digit;
    }
    if (parsed < minimum || parsed > maximum) {
        return false;
    }
    *value = parsed;
    return true;
}

typedef struct {
    ykv_app_config_t *candidate;
    ykv_config_input_error_t *error;
    ykv_config_input_status_t status;
    bool require_complete;
} apply_context_t;

static bool apply_fail(apply_context_t *context, ykv_config_input_status_t status,
                        const char *field)
{
    context->status = status;
    if (context->error != NULL) {
        context->error->status = status;
        context->error->field = field;
    }
    return false;
}

static bool visible_text_valid(const char *text, size_t length, bool allow_space)
{
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)text[i];
        if (c < 0x20U || c == 0x7fU) {
            return false;
        }
        if (!allow_space && c == ' ') {
            return false;
        }
    }
    return true;
}

static bool apply_string(apply_context_t *context, const json_member_t *member,
                         char *destination, size_t size, size_t maximum,
                         bool allow_empty, bool allow_space, const char *field)
{
    if (member == NULL) {
        return true;
    }
    if (member->kind != JSON_STRING) {
        return apply_fail(context, YKV_CONFIG_INPUT_TYPE, field);
    }
    if (member->length > maximum || member->length >= size ||
        (!allow_empty && member->length == 0U) ||
        !visible_text_valid(member->value, member->length, allow_space)) {
        return apply_fail(context, YKV_CONFIG_INPUT_LENGTH, field);
    }
    memcpy(destination, member->value, member->length + 1U);
    return true;
}

static bool apply_url(apply_context_t *context, const json_member_t *member,
                      ykv_service_config_t *service, const char *field)
{
    if (member == NULL) {
        return true;
    }
    if (member->kind != JSON_STRING) {
        return apply_fail(context, YKV_CONFIG_INPUT_TYPE, field);
    }
    if (member->length == 0U || member->length > APP_CONFIG_BASE_URL_MAX) {
        return apply_fail(context, YKV_CONFIG_INPUT_LENGTH, field);
    }
    if (!ykv_config_valid_base_url(member->value,
                                   context->candidate->network.allow_insecure_http)) {
        return apply_fail(context, YKV_CONFIG_INPUT_URL, field);
    }
    memcpy(service->base_url, member->value, member->length + 1U);
    return true;
}

static bool apply_authorization(apply_context_t *context, const json_member_t *member,
                                ykv_service_config_t *service, const char *field)
{
    char parsed[APP_CONFIG_AUTH_VALUE_MAX + 1U];
    if (member == NULL) {
        return true;
    }
    if (member->kind != JSON_STRING) {
        return apply_fail(context, YKV_CONFIG_INPUT_TYPE, field);
    }
    /* Empty input retains the previous secret. It is neither a delete nor a
     * default; only a complete replacement line changes a service credential. */
    if (member->length == 0U) {
        return true;
    }
    if (!ykv_config_parse_authorization_header(member->value, parsed, sizeof(parsed))) {
        wipe(parsed, sizeof(parsed));
        return apply_fail(context, YKV_CONFIG_INPUT_AUTH, field);
    }
    wipe(service->authorization_value, sizeof(service->authorization_value));
    memcpy(service->authorization_value, parsed, strlen(parsed) + 1U);
    wipe(parsed, sizeof(parsed));
    return true;
}

static bool apply_number(apply_context_t *context, const json_member_t *member,
                         uint32_t minimum, uint32_t maximum, void *destination,
                         size_t destination_size, const char *field)
{
    uint32_t value;
    if (member == NULL) {
        return true;
    }
    if (!config_number(member, minimum, maximum, &value)) {
        return apply_fail(context, member->kind == JSON_NUMBER ? YKV_CONFIG_INPUT_NUMBER
                                                              : YKV_CONFIG_INPUT_TYPE,
                          field);
    }
    if (destination_size == sizeof(uint16_t)) {
        *(uint16_t *)destination = (uint16_t)value;
    } else if (destination_size == sizeof(uint32_t)) {
        *(uint32_t *)destination = value;
    } else {
        return apply_fail(context, YKV_CONFIG_INPUT_TYPE, field);
    }
    return true;
}

static bool apply_boolean(apply_context_t *context, const json_member_t *member,
                          bool *destination, const char *field)
{
    if (member == NULL) {
        return true;
    }
    if (member->kind != JSON_TRUE && member->kind != JSON_FALSE) {
        return apply_fail(context, YKV_CONFIG_INPUT_TYPE, field);
    }
    *destination = member->kind == JSON_TRUE;
    return true;
}

/* True when every service field is still at its schema-4 default. Restore uses
 * this to accept the valid Wi-Fi-only first-setup stage but reject an
 * arbitrary half-filled document that would leave one service stale/empty. */
static bool app_config_services_default(const ykv_app_config_t *config)
{
    ykv_app_config_t defaults;
    ykv_app_config_defaults(&defaults);
    return memcmp(&config->stt, &defaults.stt, sizeof(defaults.stt)) == 0 &&
           memcmp(&config->llm, &defaults.llm, sizeof(defaults.llm)) == 0 &&
           memcmp(&config->tts, &defaults.tts, sizeof(defaults.tts)) == 0 &&
           memcmp(config->language, defaults.language, sizeof(defaults.language)) == 0 &&
           memcmp(config->voice_id, defaults.voice_id, sizeof(defaults.voice_id)) == 0 &&
           config->stt_max_upload_bytes == defaults.stt_max_upload_bytes &&
           config->tts_speed_x100 == defaults.tts_speed_x100;
}

static ykv_config_input_status_t apply_config_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error,
    bool require_complete)
{
    ykv_config_input_status_t result = YKV_CONFIG_INPUT_OK;
    ykv_app_config_t *merged = NULL;
    json_members_t *members = NULL;
    apply_context_t context;
    if (error != NULL) {
        error->status = YKV_CONFIG_INPUT_OK;
        error->field = NULL;
    }
    if (current == NULL || candidate == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_JSON;
            error->field = "config";
        }
        return YKV_CONFIG_INPUT_JSON;
    }
    /* Every rejected POST restores the complete previous value, including
     * retained secrets. A caller may pass an uninitialized candidate. */
    if (candidate != current) {
        memcpy(candidate, current, sizeof(*candidate));
    }
    if (body == NULL || body_length == 0U || body_length > APP_CONFIG_POST_MAX ||
        memchr(body, '\0', body_length) != NULL) {
        if (error != NULL) {
            error->status = body_length > APP_CONFIG_POST_MAX ? YKV_CONFIG_INPUT_TOO_LARGE
                                                              : YKV_CONFIG_INPUT_JSON;
            error->field = "body";
        }
        return body_length > APP_CONFIG_POST_MAX ? YKV_CONFIG_INPUT_TOO_LARGE
                                                 : YKV_CONFIG_INPUT_JSON;
    }
    /* Large parser and secret work areas stay off the HTTP worker stack. */
    merged = (ykv_app_config_t *)malloc(sizeof(*merged));
    members = (json_members_t *)malloc(sizeof(*members));
    if (merged == NULL || members == NULL) {
        free(merged);
        free(members);
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = "memory";
        }
        return YKV_CONFIG_INPUT_MEMORY;
    }
    /* Regular POST merges over the current config so omitted/empty secrets
     * retain their old values. Backup restore starts from clean defaults so a
     * missing field can never silently retain a stale device secret. */
    if (require_complete) {
        memcpy(merged, current, sizeof(*merged));
    } else {
        ykv_app_config_defaults(merged);
    }
    memset(members, 0, sizeof(*members));
    context.candidate = merged;
    context.error = error;
    context.status = YKV_CONFIG_INPUT_OK;
    context.require_complete = require_complete;
    if (!json_parse_document(body, body_length, members) || members->count == 0U) {
        result = YKV_CONFIG_INPUT_OBJECT;
        if (error != NULL) {
            error->status = result;
            error->field = "body";
        }
        goto cleanup;
    }
    bool ok = true;
    if (!json_groups_known(members, false)) {
        ok = apply_fail(&context, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown");
    } else if (!json_schema_valid(members)) {
        ok = apply_fail(&context, YKV_CONFIG_INPUT_NUMBER, "schema");
    }
    const json_member_t *m = json_find(members, "wifi", "allow_insecure_http");
    ok = ok && apply_boolean(&context, m, &merged->network.allow_insecure_http,
                             "wifi.allow_insecure_http");
    m = json_find(members, "wifi", "ssid");
    ok = ok && apply_string(&context, m, merged->network.ssid,
                            sizeof(merged->network.ssid), APP_CONFIG_SSID_MAX,
                            true, true, "wifi.ssid");
    m = json_find(members, "wifi", "password");
    if (ok && m != NULL) {
        if (m->kind == JSON_NULL) {
            wipe(merged->network.password, sizeof(merged->network.password));
        } else if (m->kind == JSON_STRING && m->length == 0U) {
            /* Missing/empty retains, as specified. */
        } else {
            ok = apply_string(&context, m, merged->network.password,
                              sizeof(merged->network.password), APP_CONFIG_WIFI_PASS_MAX,
                              true, true, "wifi.password");
        }
    }
    m = json_find(members, "wifi", "device_name");
    ok = ok && apply_string(&context, m, merged->network.device_name,
                            sizeof(merged->network.device_name),
                            APP_CONFIG_DEVICE_NAME_MAX, true, false, "wifi.device_name");

    m = json_find(members, "stt", "base_url");
    ok = ok && apply_url(&context, m, &merged->stt, "stt.base_url");
    m = json_find(members, "stt", "model_id");
    ok = ok && apply_string(&context, m, merged->stt.model_id,
                            sizeof(merged->stt.model_id), APP_CONFIG_MODEL_ID_MAX,
                            false, false, "stt.model_id");
    m = json_find(members, "stt", "authorization_header");
    ok = ok && apply_authorization(&context, m, &merged->stt, "stt.authorization_header");
    m = json_find(members, "stt", "language");
    ok = ok && apply_string(&context, m, merged->language, sizeof(merged->language),
                            APP_CONFIG_LANGUAGE_MAX, false, false, "stt.language");
    m = json_find(members, "stt", "max_upload_bytes");
    ok = ok && apply_number(&context, m, APP_CONFIG_STT_UPLOAD_STEP + YKV_WAV_HEADER_BYTES,
                            APP_CONFIG_STT_UPLOAD_MAX,
                            &merged->stt_max_upload_bytes,
                            sizeof(merged->stt_max_upload_bytes), "stt.max_upload_bytes");
    m = json_find(members, "stt", "timeout_s");
    ok = ok && apply_number(&context, m, 1U, UINT16_MAX, &merged->stt.timeout_s,
                            sizeof(merged->stt.timeout_s), "stt.timeout_s");

    m = json_find(members, "llm", "base_url");
    ok = ok && apply_url(&context, m, &merged->llm, "llm.base_url");
    m = json_find(members, "llm", "model_id");
    ok = ok && apply_string(&context, m, merged->llm.model_id,
                            sizeof(merged->llm.model_id), APP_CONFIG_MODEL_ID_MAX,
                            false, false, "llm.model_id");
    m = json_find(members, "llm", "authorization_header");
    ok = ok && apply_authorization(&context, m, &merged->llm, "llm.authorization_header");
    m = json_find(members, "llm", "timeout_s");
    ok = ok && apply_number(&context, m, 1U, UINT16_MAX, &merged->llm.timeout_s,
                            sizeof(merged->llm.timeout_s), "llm.timeout_s");

    m = json_find(members, "tts", "base_url");
    ok = ok && apply_url(&context, m, &merged->tts, "tts.base_url");
    m = json_find(members, "tts", "model_id");
    ok = ok && apply_string(&context, m, merged->tts.model_id,
                            sizeof(merged->tts.model_id), APP_CONFIG_MODEL_ID_MAX,
                            false, false, "tts.model_id");
    m = json_find(members, "tts", "voice_id");
    ok = ok && apply_string(&context, m, merged->voice_id, sizeof(merged->voice_id),
                            APP_CONFIG_VOICE_ID_MAX, false, false, "tts.voice_id");
    m = json_find(members, "tts", "authorization_header");
    ok = ok && apply_authorization(&context, m, &merged->tts, "tts.authorization_header");
    m = json_find(members, "tts", "speed");
    ok = ok && apply_number(&context, m, 50U, 200U, &merged->tts_speed_x100,
                            sizeof(merged->tts_speed_x100), "tts.speed");
    m = json_find(members, "tts", "timeout_s");
    ok = ok && apply_number(&context, m, 1U, UINT16_MAX, &merged->tts.timeout_s,
                            sizeof(merged->tts.timeout_s), "tts.timeout_s");

    if (ok && ((merged->stt_max_upload_bytes - YKV_WAV_HEADER_BYTES) %
               APP_CONFIG_STT_UPLOAD_STEP) != 0U) {
        ok = apply_fail(&context, YKV_CONFIG_INPUT_NUMBER, "stt.max_upload_bytes");
    }
    if (ok) {
        for (size_t i = 0; ok && i < members->count; ++i) {
            const char *group = members->members[i].group;
            const char *name = members->members[i].name;
            const bool known =
                (strcmp(group, "wifi") == 0 &&
                 (strcmp(name, "ssid") == 0 || strcmp(name, "password") == 0 ||
                  strcmp(name, "device_name") == 0 ||
                  strcmp(name, "allow_insecure_http") == 0)) ||
                (strcmp(group, "stt") == 0 &&
                 (strcmp(name, "base_url") == 0 || strcmp(name, "model_id") == 0 ||
                  strcmp(name, "authorization_header") == 0 ||
                  strcmp(name, "language") == 0 ||
                  strcmp(name, "max_upload_bytes") == 0 ||
                  strcmp(name, "timeout_s") == 0)) ||
                (strcmp(group, "llm") == 0 &&
                 (strcmp(name, "base_url") == 0 || strcmp(name, "model_id") == 0 ||
                  strcmp(name, "authorization_header") == 0 ||
                  strcmp(name, "timeout_s") == 0)) ||
                (strcmp(group, "tts") == 0 &&
                 (strcmp(name, "base_url") == 0 || strcmp(name, "model_id") == 0 ||
                  strcmp(name, "voice_id") == 0 ||
                  strcmp(name, "authorization_header") == 0 ||
                  strcmp(name, "speed") == 0 ||
                  strcmp(name, "timeout_s") == 0));
            if (!known) {
                ok = apply_fail(&context, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown");
                break;
            }
        }
    }
    if (!ok) {
        result = context.status == YKV_CONFIG_INPUT_OK ? YKV_CONFIG_INPUT_JSON
                                                       : context.status;
        goto cleanup;
    }
    merged->version = APP_CONFIG_SCHEMA_VERSION;
    merged->complete = ykv_app_config_complete(merged, NULL, 0U);
    if (!merged->complete) {
        if (context.require_complete || !ykv_app_config_wifi_ready(merged) ||
            !app_config_services_default(merged)) {
            result = YKV_CONFIG_INPUT_INCOMPLETE;
            if (error != NULL) {
                error->status = result;
                error->field = "config";
            }
            goto cleanup;
        }
        /* Restore-only: preserve the valid Wi-Fi-only provisioning stage (a
         * stopped first-setup flow), which the regular full POST still rejects. */
        merged->complete = false;
    }
    memcpy(candidate, merged, sizeof(*candidate));
    result = YKV_CONFIG_INPUT_OK;
cleanup:
    wipe((char *)merged, sizeof(*merged));
    wipe((char *)members, sizeof(*members));
    free(merged);
    free(members);
    return result;
}

ykv_config_input_status_t ykv_app_config_apply_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error)
{
    return apply_config_json(current, body, body_length, candidate, error, true);
}

ykv_config_input_status_t ykv_app_config_apply_backup_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error)
{
    return apply_config_json(current, body, body_length, candidate, error, false);
}

bool ykv_app_config_wifi_ready(const ykv_app_config_t *config)
{
    return config != NULL && config->version == APP_CONFIG_SCHEMA_VERSION &&
           config->network.ssid[0] != '\0';
}

ykv_config_input_status_t ykv_app_config_apply_wifi_json(
    const ykv_app_config_t *current, const char *body, size_t body_length,
    ykv_app_config_t *candidate, ykv_config_input_error_t *error)
{
    ykv_config_input_status_t result = YKV_CONFIG_INPUT_OK;
    ykv_app_config_t *merged = NULL;
    json_members_t *members = NULL;
    apply_context_t context;
    if (error != NULL) {
        error->status = YKV_CONFIG_INPUT_OK;
        error->field = NULL;
    }
    if (current == NULL || candidate == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_JSON;
            error->field = "config";
        }
        return YKV_CONFIG_INPUT_JSON;
    }
    if (candidate != current) {
        memcpy(candidate, current, sizeof(*candidate));
    }
    if (body == NULL || body_length == 0U || body_length > APP_CONFIG_POST_MAX ||
        memchr(body, '\0', body_length) != NULL) {
        if (error != NULL) {
            error->status = body_length > APP_CONFIG_POST_MAX ? YKV_CONFIG_INPUT_TOO_LARGE
                                                               : YKV_CONFIG_INPUT_JSON;
            error->field = "body";
        }
        return body_length > APP_CONFIG_POST_MAX ? YKV_CONFIG_INPUT_TOO_LARGE
                                                 : YKV_CONFIG_INPUT_JSON;
    }
    merged = (ykv_app_config_t *)malloc(sizeof(*merged));
    members = (json_members_t *)malloc(sizeof(*members));
    if (merged == NULL || members == NULL) {
        free(merged);
        free(members);
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = "memory";
        }
        return YKV_CONFIG_INPUT_MEMORY;
    }
    memcpy(merged, current, sizeof(*merged));
    memset(members, 0, sizeof(*members));
    context.candidate = merged;
    context.error = error;
    context.status = YKV_CONFIG_INPUT_OK;
    if (!json_parse_document(body, body_length, members) || members->count == 0U) {
        result = YKV_CONFIG_INPUT_OBJECT;
        if (error != NULL) {
            error->status = result;
            error->field = "body";
        }
        goto cleanup;
    }
    bool ok = true;
    if (!json_groups_known(members, true)) {
        ok = apply_fail(&context, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown");
    } else if (!json_schema_valid(members)) {
        ok = apply_fail(&context, YKV_CONFIG_INPUT_NUMBER, "schema");
    }
    for (size_t i = 0; ok && i < members->count; ++i) {
        const char *group = members->members[i].group;
        const char *name = members->members[i].name;
        const bool known = strcmp(group, "wifi") == 0 &&
            (strcmp(name, "ssid") == 0 || strcmp(name, "password") == 0 ||
             strcmp(name, "device_name") == 0 ||
             strcmp(name, "allow_insecure_http") == 0);
        if (!known) {
            ok = apply_fail(&context, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown");
            break;
        }
    }
    const json_member_t *ssid = json_find(members, "wifi", "ssid");
    if (ok && (ssid == NULL || ssid->kind != JSON_STRING || ssid->length == 0U)) {
        ok = apply_fail(&context, ssid == NULL ? YKV_CONFIG_INPUT_INCOMPLETE
                                               : (ssid->length == 0U ? YKV_CONFIG_INPUT_LENGTH
                                                                     : YKV_CONFIG_INPUT_TYPE),
                        "wifi.ssid");
    }
    if (ok) {
        ok = apply_boolean(&context, json_find(members, "wifi", "allow_insecure_http"),
                           &merged->network.allow_insecure_http,
                           "wifi.allow_insecure_http");
    }
    if (ok) {
        ok = apply_string(&context, ssid, merged->network.ssid,
                          sizeof(merged->network.ssid), APP_CONFIG_SSID_MAX,
                          false, true, "wifi.ssid");
    }
    const json_member_t *password = json_find(members, "wifi", "password");
    if (ok && password != NULL) {
        if (password->kind == JSON_NULL) {
            wipe(merged->network.password, sizeof(merged->network.password));
        } else if (password->kind == JSON_STRING && password->length == 0U) {
            /* Empty retains the previous password. */
        } else {
            ok = apply_string(&context, password, merged->network.password,
                              sizeof(merged->network.password), APP_CONFIG_WIFI_PASS_MAX,
                              true, true, "wifi.password");
        }
    }
    if (ok) {
        ok = apply_string(&context, json_find(members, "wifi", "device_name"),
                          merged->network.device_name,
                          sizeof(merged->network.device_name),
                          APP_CONFIG_DEVICE_NAME_MAX, true, false, "wifi.device_name");
    }
    if (!ok) {
        result = context.status == YKV_CONFIG_INPUT_OK ? YKV_CONFIG_INPUT_JSON
                                                       : context.status;
        goto cleanup;
    }
    merged->version = APP_CONFIG_SCHEMA_VERSION;
    merged->complete = ykv_app_config_complete(merged, NULL, 0U);
    if (!ykv_app_config_wifi_ready(merged)) {
        result = YKV_CONFIG_INPUT_INCOMPLETE;
        if (error != NULL) {
            error->status = result;
            error->field = "wifi.ssid";
        }
        goto cleanup;
    }
    memcpy(candidate, merged, sizeof(*candidate));
    result = YKV_CONFIG_INPUT_OK;
cleanup:
    wipe_bytes(merged, sizeof(*merged));
    wipe_bytes(members, sizeof(*members));
    free(merged);
    free(members);
    return result;
}

static bool missing_append(char *missing, size_t size, const char *name)
{
    if (missing == NULL || size == 0U) {
        return true;
    }
    const size_t used = strlen(missing);
    if (used != 0U) {
        if (used + 2U >= size) {
            return false;
        }
        missing[used] = ',';
        missing[used + 1U] = '\0';
    }
    const size_t name_length = strlen(name);
    if (strlen(missing) + name_length >= size) {
        return false;
    }
    memcpy(missing + strlen(missing), name, name_length + 1U);
    return true;
}

bool ykv_app_config_complete(const ykv_app_config_t *config,
                             char *missing, size_t missing_size)
{
    if (missing != NULL && missing_size > 0U) {
        missing[0] = '\0';
    }
    if (config == NULL) {
        if (missing != NULL && missing_size > 0U) {
            (void)snprintf(missing, missing_size, "config");
        }
        return false;
    }
    bool complete = true;
#define REQUIRE(condition, name)                                                   \
    do {                                                                           \
        if (!(condition)) {                                                        \
            complete = false;                                                      \
            (void)missing_append(missing, missing_size, name);                      \
        }                                                                          \
    } while (0)
    REQUIRE(config->version == APP_CONFIG_SCHEMA_VERSION, "schema");
    REQUIRE(config->network.ssid[0] != '\0', "wifi.ssid");
    REQUIRE(ykv_config_valid_base_url(config->stt.base_url,
                                      config->network.allow_insecure_http),
            "stt.base_url");
    REQUIRE(config->stt.model_id[0] != '\0', "stt.model_id");
    REQUIRE(config->stt.authorization_value[0] != '\0', "stt.authorization_header");
    REQUIRE(config->language[0] != '\0', "stt.language");
    REQUIRE(ykv_config_valid_base_url(config->llm.base_url,
                                      config->network.allow_insecure_http),
            "llm.base_url");
    REQUIRE(config->llm.model_id[0] != '\0', "llm.model_id");
    REQUIRE(config->llm.authorization_value[0] != '\0', "llm.authorization_header");
    REQUIRE(ykv_config_valid_base_url(config->tts.base_url,
                                      config->network.allow_insecure_http),
            "tts.base_url");
    REQUIRE(config->tts.model_id[0] != '\0', "tts.model_id");
    REQUIRE(config->voice_id[0] != '\0', "tts.voice_id");
    REQUIRE(config->tts.authorization_value[0] != '\0', "tts.authorization_header");
    REQUIRE(config->stt.timeout_s >= 1U, "stt.timeout_s");
    REQUIRE(config->llm.timeout_s >= 1U, "llm.timeout_s");
    REQUIRE(config->tts.timeout_s >= 1U, "tts.timeout_s");
    REQUIRE(config->stt_max_upload_bytes >= APP_CONFIG_STT_UPLOAD_STEP + YKV_WAV_HEADER_BYTES &&
            config->stt_max_upload_bytes <= APP_CONFIG_STT_UPLOAD_MAX &&
            ((config->stt_max_upload_bytes - YKV_WAV_HEADER_BYTES) %
             APP_CONFIG_STT_UPLOAD_STEP) == 0U,
            "stt.max_upload_bytes");
    REQUIRE(config->tts_speed_x100 >= 50U && config->tts_speed_x100 <= 200U,
            "tts.speed");
#undef REQUIRE
    return complete;
}

typedef struct {
    char *output;
    size_t capacity;
    size_t used;
    bool ok;
} json_writer_t;

static void json_writer_begin(json_writer_t *writer)
{
    writer->used = 0U;
    writer->ok = writer->output == NULL || writer->capacity > 0U;
    if (writer->ok && writer->output != NULL) {
        writer->output[0] = '\0';
    }
}

static bool json_writer_room(json_writer_t *writer, size_t length)
{
    if (!writer->ok) {
        return false;
    }
    if (writer->output == NULL) {
        if (length > SIZE_MAX - writer->used) {
            writer->ok = false;
            return false;
        }
        return true;
    }
    if (writer->capacity == 0U || writer->used > writer->capacity - 1U ||
        length > writer->capacity - 1U - writer->used) {
        writer->ok = false;
        return false;
    }
    return true;
}

static void json_writer_text_n(json_writer_t *writer, const char *text,
                               size_t length)
{
    if (!json_writer_room(writer, length)) {
        return;
    }
    if (writer->output != NULL) {
        memcpy(writer->output + writer->used, text, length);
        writer->used += length;
        writer->output[writer->used] = '\0';
    } else {
        writer->used += length;
    }
}

static void json_writer_text(json_writer_t *writer, const char *text)
{
    json_writer_text_n(writer, text, strlen(text));
}

static void json_writer_char(json_writer_t *writer, char c)
{
    json_writer_text_n(writer, &c, 1U);
}

static void json_writer_string(json_writer_t *writer, const char *text)
{
    if (!writer->ok) {
        return;
    }
    json_writer_char(writer, '"');
    const char *value = text != NULL ? text : "";
    for (const unsigned char *p = (const unsigned char *)value;
         *p != 0U && writer->ok; ++p) {
        if (*p == '"' || *p == '\\') {
            json_writer_char(writer, '\\');
            json_writer_char(writer, (char)*p);
        } else if (*p < 0x20U || *p == 0x7fU) {
            char escape[7];
            (void)snprintf(escape, sizeof(escape), "\\u%04x", (unsigned)*p);
            json_writer_text(writer, escape);
        } else {
            json_writer_char(writer, (char)*p);
        }
    }
    if (writer->ok) {
        json_writer_char(writer, '"');
    }
}

static void json_writer_number(json_writer_t *writer, uint32_t number)
{
    char text[12];
    (void)snprintf(text, sizeof(text), "%u", (unsigned)number);
    json_writer_text(writer, text);
}

bool ykv_app_config_public_json(const ykv_app_config_t *config,
                                char *output, size_t output_size)
{
    if (config == NULL) {
        return false;
    }
    json_writer_t writer = { output, output_size, 0U, false };
    json_writer_begin(&writer);
    json_writer_text(&writer, "{\"schema\":");
    json_writer_number(&writer, APP_CONFIG_SCHEMA_VERSION);
    json_writer_text(&writer, ",\"wifi\":{\"ssid\":");
    json_writer_string(&writer, config->network.ssid);
    json_writer_text(&writer, ",\"device_name\":");
    json_writer_string(&writer, config->network.device_name);
    json_writer_text(&writer, ",\"allow_insecure_http\":");
    json_writer_text(&writer, config->network.allow_insecure_http ? "true" : "false");
    json_writer_text(&writer, ",\"password_configured\":");
    json_writer_text(&writer, config->network.password[0] != '\0' ? "true" : "false");
    json_writer_text(&writer, "},\"stt\":{\"base_url\":");
    json_writer_string(&writer, config->stt.base_url);
    json_writer_text(&writer, ",\"model_id\":");
    json_writer_string(&writer, config->stt.model_id);
    json_writer_text(&writer, ",\"language\":");
    json_writer_string(&writer, config->language);
    json_writer_text(&writer, ",\"max_upload_bytes\":");
    json_writer_number(&writer, config->stt_max_upload_bytes);
    json_writer_text(&writer, ",\"timeout_s\":");
    json_writer_number(&writer, config->stt.timeout_s);
    json_writer_text(&writer, ",\"headers_configured\":");
    json_writer_text(&writer, config->stt.authorization_value[0] != '\0' ? "true" : "false");
    json_writer_text(&writer, "},\"llm\":{\"base_url\":");
    json_writer_string(&writer, config->llm.base_url);
    json_writer_text(&writer, ",\"model_id\":");
    json_writer_string(&writer, config->llm.model_id);
    json_writer_text(&writer, ",\"timeout_s\":");
    json_writer_number(&writer, config->llm.timeout_s);
    json_writer_text(&writer, ",\"headers_configured\":");
    json_writer_text(&writer, config->llm.authorization_value[0] != '\0' ? "true" : "false");
    json_writer_text(&writer, "},\"tts\":{\"base_url\":");
    json_writer_string(&writer, config->tts.base_url);
    json_writer_text(&writer, ",\"model_id\":");
    json_writer_string(&writer, config->tts.model_id);
    json_writer_text(&writer, ",\"voice_id\":");
    json_writer_string(&writer, config->voice_id);
    json_writer_text(&writer, ",\"speed\":");
    json_writer_number(&writer, config->tts_speed_x100);
    json_writer_text(&writer, ",\"timeout_s\":");
    json_writer_number(&writer, config->tts.timeout_s);
    json_writer_text(&writer, ",\"headers_configured\":");
    json_writer_text(&writer, config->tts.authorization_value[0] != '\0' ? "true" : "false");
    json_writer_text(&writer, "}");
    char missing[APP_CONFIG_MISSING_MAX];
    const bool complete = ykv_app_config_complete(config, missing, sizeof(missing));
    json_writer_text(&writer, ",\"wifi_ready\":");
    json_writer_text(&writer, ykv_app_config_wifi_ready(config) ? "true" : "false");
    json_writer_text(&writer, ",\"complete\":");
    json_writer_text(&writer, complete ? "true" : "false");
    json_writer_text(&writer, ",\"missing\":");
    json_writer_string(&writer, missing);
    json_writer_text(&writer, "}");
    return writer.ok;
}

static void write_backup_authorization(json_writer_t *writer,
                                       const char *authorization_value)
{
    if (authorization_value[0] == '\0') {
        json_writer_string(writer, "");
        return;
    }
    char line[APP_CONFIG_AUTH_HEADER_MAX + 1U];
    const int written = snprintf(line, sizeof(line), "Authorization: %s",
                                 authorization_value);
    if (written <= 0 || (size_t)written >= sizeof(line)) {
        writer->ok = false;
        return;
    }
    json_writer_string(writer, line);
    wipe(line, sizeof(line));
}

/* Full plaintext backup document. The schema matches the restore contract:
 * every field (including secrets) is emitted and accepted by the strict
 * per-service validators; GET /api/config remains the secret-free view. */
static bool write_backup_json_body(const ykv_app_config_t *config,
                                   bool include_services,
                                   json_writer_t *writer)
{
    if (config == NULL || writer == NULL) {
        return false;
    }
    const bool complete = ykv_app_config_complete(config, NULL, 0U);
    if (include_services && !complete) {
        return false;
    }
    json_writer_begin(writer);
    json_writer_text(writer, "{\"schema\":");
    json_writer_number(writer, APP_CONFIG_SCHEMA_VERSION);
    json_writer_text(writer, ",\"wifi\":{\"ssid\":");
    json_writer_string(writer, config->network.ssid);
    json_writer_text(writer, ",\"password\":");
    json_writer_string(writer, config->network.password);
    json_writer_text(writer, ",\"device_name\":");
    json_writer_string(writer, config->network.device_name);
    json_writer_text(writer, ",\"allow_insecure_http\":");
    json_writer_text(writer, config->network.allow_insecure_http ? "true" : "false");
    json_writer_text(writer, "}");
    if (include_services) {
        json_writer_text(writer, ",\"stt\":{\"base_url\":");
        json_writer_string(writer, config->stt.base_url);
        json_writer_text(writer, ",\"model_id\":");
        json_writer_string(writer, config->stt.model_id);
        json_writer_text(writer, ",\"authorization_header\":");
        write_backup_authorization(writer, config->stt.authorization_value);
        json_writer_text(writer, ",\"language\":");
        json_writer_string(writer, config->language);
        json_writer_text(writer, ",\"max_upload_bytes\":");
        json_writer_number(writer, config->stt_max_upload_bytes);
        json_writer_text(writer, ",\"timeout_s\":");
        json_writer_number(writer, config->stt.timeout_s);
        json_writer_text(writer, "},\"llm\":{\"base_url\":");
        json_writer_string(writer, config->llm.base_url);
        json_writer_text(writer, ",\"model_id\":");
        json_writer_string(writer, config->llm.model_id);
        json_writer_text(writer, ",\"authorization_header\":");
        write_backup_authorization(writer, config->llm.authorization_value);
        json_writer_text(writer, ",\"timeout_s\":");
        json_writer_number(writer, config->llm.timeout_s);
        json_writer_text(writer, "},\"tts\":{\"base_url\":");
        json_writer_string(writer, config->tts.base_url);
        json_writer_text(writer, ",\"model_id\":");
        json_writer_string(writer, config->tts.model_id);
        json_writer_text(writer, ",\"voice_id\":");
        json_writer_string(writer, config->voice_id);
        json_writer_text(writer, ",\"authorization_header\":");
        write_backup_authorization(writer, config->tts.authorization_value);
        json_writer_text(writer, ",\"speed\":");
        json_writer_number(writer, config->tts_speed_x100);
        json_writer_text(writer, ",\"timeout_s\":");
        json_writer_number(writer, config->tts.timeout_s);
        json_writer_text(writer, "}");
    }
    json_writer_text(writer, "}");
    return writer->ok;
}

bool ykv_app_config_backup_json(const ykv_app_config_t *config,
                                bool include_services,
                                char *output, size_t output_size)
{
    if (output == NULL || output_size == 0U) {
        return false;
    }
    json_writer_t writer = { output, output_size, 0U, false };
    if (!write_backup_json_body(config, include_services, &writer) ||
        !writer.ok || writer.used >= output_size) {
        output[0] = '\0';
        return false;
    }
    output[writer.used] = '\0';
    return true;
}

size_t ykv_app_config_backup_json_size(const ykv_app_config_t *config,
                                       bool include_services)
{
    json_writer_t writer = { NULL, 0U, 0U, false };
    if (!write_backup_json_body(config, include_services, &writer) ||
        !writer.ok || writer.used == SIZE_MAX) {
        return 0U;
    }
    return writer.used + 1U;
}

bool ykv_app_config_endpoint(const ykv_service_config_t *service, bool allow_insecure_http,
                             const char *suffix, char *output, size_t output_size)
{
    if (service == NULL || suffix == NULL || output == NULL ||
        !ykv_config_valid_base_url(service->base_url, allow_insecure_http) ||
        (strcmp(suffix, "/audio/transcriptions") != 0 &&
         strcmp(suffix, "/chat/completions") != 0 &&
         strcmp(suffix, "/audio/speech") != 0)) {
        return false;
    }
    const int written = snprintf(output, output_size, "%s%s", service->base_url, suffix);
    return written > 0 && (size_t)written < output_size;
}

const char *ykv_config_input_status_name(ykv_config_input_status_t status)
{
    switch (status) {
    case YKV_CONFIG_INPUT_OK: return "ok";
    case YKV_CONFIG_INPUT_JSON: return "invalid_json";
    case YKV_CONFIG_INPUT_OBJECT: return "invalid_object";
    case YKV_CONFIG_INPUT_UNKNOWN_FIELD: return "unknown_field";
    case YKV_CONFIG_INPUT_TYPE: return "invalid_type";
    case YKV_CONFIG_INPUT_LENGTH: return "invalid_length";
    case YKV_CONFIG_INPUT_URL: return "invalid_base_url";
    case YKV_CONFIG_INPUT_AUTH: return "invalid_authorization_header";
    case YKV_CONFIG_INPUT_NUMBER: return "invalid_number";
    case YKV_CONFIG_INPUT_TOO_LARGE: return "too_large";
    case YKV_CONFIG_INPUT_INCOMPLETE: return "incomplete";
    case YKV_CONFIG_INPUT_MEMORY: return "memory";
    default: return "invalid";
    }
}

#include "llm_test_config.h"

#include "cJSON.h"

#include <ctype.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static void wipe(void *memory, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (length-- > 0U) *p++ = 0U;
}

static void prompt_release(ykv_llm_test_config_t *config)
{
    if (config == NULL || config->system_prompt == NULL) return;
    const size_t length = strlen(config->system_prompt);
    wipe(config->system_prompt, length + 1U);
    free(config->system_prompt);
    config->system_prompt = NULL;
    config->system_prompt_length = 0U;
}

void ykv_llm_test_defaults(ykv_llm_test_config_t *config)
{
    if (config == NULL) return;
    /* Contract: the object is fresh or already wiped. Never free an unknown
     * pointer from stack/malloc garbage here. */
    memset(config, 0, sizeof(*config));
    config->schema = YKV_LLM_TEST_SCHEMA_VERSION;
    config->timeout_s = YKV_LLM_TEST_TIMEOUT_DEFAULT;
    config->silence_ms = YKV_LLM_TEST_SILENCE_DEFAULT_MS;
    (void)memcpy(config->language, "tr", 3U);
}

void ykv_llm_test_wipe(ykv_llm_test_config_t *config)
{
    if (config == NULL) return;
    prompt_release(config);
    wipe(config, sizeof(*config));
}

const char *ykv_llm_test_system_prompt(const ykv_llm_test_config_t *config)
{
    if (config == NULL || config->system_prompt == NULL) return "";
    return config->system_prompt;
}

bool ykv_llm_test_set_system_prompt(ykv_llm_test_config_t *config,
                                    const char *text)
{
    if (config == NULL) return false;
    if (text == NULL || text[0] == '\0') {
        prompt_release(config);
        return true;
    }
    if (!ykv_llm_test_system_prompt_valid(text)) return false;
    const size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1U);
    if (copy == NULL) return false;
    memcpy(copy, text, length + 1U);
    prompt_release(config);
    config->system_prompt = copy;
    config->system_prompt_length = length;
    return true;
}

uint16_t ykv_llm_test_silence_ms(const ykv_llm_test_config_t *config)
{
    if (config == NULL || config->silence_ms < YKV_LLM_TEST_SILENCE_MIN_MS ||
        config->silence_ms > YKV_LLM_TEST_SILENCE_MAX_MS) {
        return YKV_LLM_TEST_SILENCE_DEFAULT_MS;
    }
    return config->silence_ms;
}

static bool visible_text(const char *text, size_t length)
{
    if (length == 0U) return false;
    for (size_t i = 0U; i < length; ++i) {
        const unsigned char c = (unsigned char)text[i];
        if (c <= 0x20U || c == 0x7fU) return false;
    }
    return true;
}

/* Strict UTF-8 (no overlong forms, surrogates or values above U+10FFFF). */
static size_t system_prompt_scalar(const unsigned char *text, size_t remaining)
{
    if (remaining == 0U) return 0U;
    if (text[0] < 0x80U) return 1U;
    size_t size;
    unsigned value;
    unsigned minimum;
    if (text[0] >= 0xc2U && text[0] <= 0xdfU) {
        size = 2U; value = text[0] & 0x1fU; minimum = 0x80U;
    } else if (text[0] >= 0xe0U && text[0] <= 0xefU) {
        size = 3U; value = text[0] & 0x0fU; minimum = 0x800U;
    } else if (text[0] >= 0xf0U && text[0] <= 0xf4U) {
        size = 4U; value = text[0] & 0x07U; minimum = 0x10000U;
    } else {
        return 0U;
    }
    if (remaining < size) return 0U;
    for (size_t i = 1U; i < size; ++i) {
        if ((text[i] & 0xc0U) != 0x80U) return 0U;
        value = (value << 6) | (text[i] & 0x3fU);
    }
    if (value < minimum || value > 0x10ffffU ||
        (value >= 0xd800U && value <= 0xdfffU)) return 0U;
    return size;
}

bool ykv_llm_test_system_prompt_valid(const char *text)
{
    if (text == NULL || text[0] == '\0') return true;
    const size_t length = strlen(text);
    const unsigned char *p = (const unsigned char *)text;
    size_t remaining = length;
    while (remaining != 0U) {
        const unsigned char c = p[0];
        if (c < 0x20U && c != '\t' && c != '\n' && c != '\r') return false;
        if (c == 0x7fU) return false;
        const size_t size = system_prompt_scalar(p, remaining);
        if (size == 0U) return false;
        p += size;
        remaining -= size;
    }
    return true;
}

static bool header_name_valid(const char *name, size_t length)
{
    if (length == 0U || length > YKV_LLM_TEST_HEADER_NAME_MAX) return false;
    for (size_t i = 0U; i < length; ++i) {
        const unsigned char c = (unsigned char)name[i];
        const bool token = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                           (c >= 'a' && c <= 'z') || strchr("!#$%&'*+-.^_`|~", (int)c) != NULL;
        if (!token) return false;
    }
    return true;
}

static bool header_name_managed(const char *name)
{
    static const char *const kManaged[] = {
        "Host", "Content-Length", "Transfer-Encoding", "Connection",
        "Content-Type", "Accept", "Accept-Encoding", "Upgrade", "TE",
    };
    for (size_t i = 0U; i < sizeof(kManaged) / sizeof(kManaged[0]); ++i) {
        const char *a = name;
        const char *b = kManaged[i];
        while (*a != '\0' && *b != '\0' &&
               tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            ++a;
            ++b;
        }
        if (*a == '\0' && *b == '\0') return true;
    }
    return false;
}

static bool header_value_valid(const char *value, size_t length)
{
    if (length == 0U || length > YKV_LLM_TEST_HEADER_VALUE_MAX) return false;
    for (size_t i = 0U; i < length; ++i) {
        const unsigned char c = (unsigned char)value[i];
        if (c < 0x20U || c > 0x7eU) return false;
    }
    return true;
}

static bool header_names_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0' &&
           tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static const ykv_llm_test_header_t *find_header(
    const ykv_llm_test_config_t *config, const char *name)
{
    for (size_t i = 0U; i < config->header_count; ++i) {
        if (header_names_equal(config->headers[i].name, name)) {
            return &config->headers[i];
        }
    }
    return NULL;
}

/* Extra request-body fields. Names are limited to characters that are safe in
 * both a JSON member name and a multipart form field; the managed keys are
 * refused because the firmware already writes them. */
static bool extra_name_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
           c == '[' || c == ']';
}

bool ykv_llm_test_extra_name_valid(const char *name)
{
    if (name == NULL) return false;
    const size_t length = strlen(name);
    if (length == 0U || length > YKV_LLM_TEST_EXTRA_NAME_MAX) return false;
    for (size_t i = 0U; i < length; ++i) {
        if (!extra_name_char((unsigned char)name[i])) return false;
    }
    return true;
}

bool ykv_llm_test_extra_reserved(const char *name)
{
    static const char *const managed[] = {
        "model", "messages", "stream", "input", "voice", "file",
        "language", "response_format", "speed", "temperature",
    };
    if (name == NULL) return false;
    for (size_t i = 0U; i < sizeof(managed) / sizeof(managed[0]); ++i) {
        if (header_names_equal(managed[i], name)) return true;
    }
    return false;
}

static bool json_number_valid(const char *value)
{
    const char *p = value;
    if (*p == '-') ++p;
    if (*p == '0') {
        ++p;
        if (*p >= '0' && *p <= '9') return false;
    } else if (*p >= '1' && *p <= '9') {
        while (*p >= '0' && *p <= '9') ++p;
    } else {
        return false;
    }
    if (*p == '.') {
        ++p;
        if (*p < '0' || *p > '9') return false;
        while (*p >= '0' && *p <= '9') ++p;
    }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (*p < '0' || *p > '9') return false;
        while (*p >= '0' && *p <= '9') ++p;
    }
    return *p == '\0';
}

bool ykv_llm_test_extra_value_valid(uint8_t type, const char *value)
{
    if (value == NULL) return false;
    const size_t length = strlen(value);
    if (length == 0U || length > YKV_LLM_TEST_EXTRA_VALUE_MAX) return false;
    for (size_t i = 0U; i < length; ++i) {
        const unsigned char c = (unsigned char)value[i];
        if (c < 0x20U || c == 0x7fU) return false;
    }
    switch (type) {
    case YKV_LLM_TEST_EXTRA_STRING:
        return true;
    case YKV_LLM_TEST_EXTRA_NUMBER:
        return json_number_valid(value);
    case YKV_LLM_TEST_EXTRA_BOOLEAN:
        return strcmp(value, "true") == 0 || strcmp(value, "false") == 0;
    case YKV_LLM_TEST_EXTRA_JSON: {
        const char *end = NULL;
        cJSON *root = cJSON_ParseWithLengthOpts(value, length + 1U, &end, true);
        const bool valid = root != NULL && end != NULL && *end == '\0';
        cJSON_Delete(root);
        return valid;
    }
    default:
        return false;
    }
}

bool ykv_llm_test_extras_valid(const ykv_llm_test_config_t *config)
{
    if (config == NULL || config->extra_count > YKV_LLM_TEST_MAX_EXTRAS) {
        return false;
    }
    for (size_t i = 0U; i < config->extra_count; ++i) {
        const ykv_llm_test_extra_t *extra = &config->extras[i];
        if (!ykv_llm_test_extra_name_valid(extra->name) ||
            ykv_llm_test_extra_reserved(extra->name) ||
            !ykv_llm_test_extra_value_valid(extra->type, extra->value)) {
            return false;
        }
        for (size_t j = 0U; j < i; ++j) {
            if (header_names_equal(config->extras[j].name, extra->name)) {
                return false;
            }
        }
    }
    return true;
}

bool ykv_llm_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http)
{
    /* allow_insecure_http is legacy and ignored by ykv_config_valid_base_url(). */
    if (config == NULL || config->schema != YKV_LLM_TEST_SCHEMA_VERSION ||
        !ykv_config_valid_base_url(config->base_url, allow_insecure_http) ||
        !visible_text(config->model_id, strlen(config->model_id)) ||
        strlen(config->model_id) > YKV_LLM_TEST_MODEL_MAX ||
        !visible_text(config->language, strlen(config->language)) ||
        strlen(config->language) > APP_CONFIG_LANGUAGE_MAX ||
        config->timeout_s < 1U ||
        config->timeout_s > YKV_LLM_TEST_TIMEOUT_MAX ||
        !ykv_llm_test_system_prompt_valid(config->system_prompt) ||
        (config->system_prompt == NULL && config->system_prompt_length != 0U) ||
        (config->system_prompt != NULL &&
         config->system_prompt_length != strlen(config->system_prompt)) ||
        config->header_count > YKV_LLM_TEST_MAX_HEADERS ||
        !ykv_llm_test_extras_valid(config)) {
        return false;
    }
    const size_t voice_length = strlen(config->voice_id);
    if (voice_length > APP_CONFIG_VOICE_ID_MAX ||
        (voice_length > 0U && !visible_text(config->voice_id, voice_length))) {
        return false;
    }
    for (size_t i = 0U; i < config->header_count; ++i) {
        const ykv_llm_test_header_t *header = &config->headers[i];
        if (!header_name_valid(header->name, strlen(header->name)) ||
            header_name_managed(header->name) ||
            !header_value_valid(header->value, strlen(header->value))) {
            return false;
        }
        for (size_t j = 0U; j < i; ++j) {
            if (header_names_equal(config->headers[j].name, header->name)) return false;
        }
    }
    return true;
}

bool ykv_tts_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http)
{
    return ykv_llm_test_config_valid(config, allow_insecure_http) &&
           visible_text(config->voice_id, strlen(config->voice_id));
}

bool ykv_stt_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http)
{
    return ykv_llm_test_config_valid(config, allow_insecure_http) &&
           visible_text(config->language, strlen(config->language));
}

/* Match the former cJSON require_null_terminated contract for a body parsed in
 * place with an explicit length: only JSON whitespace may follow the value;
 * trailing garbage or an embedded NUL after the value is rejected. */
static bool json_trailing_whitespace_only(const char *body, size_t body_length,
                                          const char *end)
{
    if (body == NULL || end == NULL) return false;
    const char *const limit = body + body_length;
    if (end < body || end > limit) return false;
    while (end < limit && (*end == ' ' || *end == '\t' ||
                           *end == '\r' || *end == '\n')) {
        ++end;
    }
    return end == limit;
}

static bool fail(ykv_config_input_error_t *error, ykv_config_input_status_t status,
                 const char *field, ykv_config_input_status_t *result)
{
    if (error != NULL) {
        error->status = status;
        error->field = field;
    }
    *result = status;
    return false;
}

static bool copy_string(char *destination, size_t size, const char *value,
                        size_t length)
{
    if (length >= size) return false;
    memcpy(destination, value, length);
    destination[length] = '\0';
    return true;
}

static bool apply_headers(const cJSON *headers, const ykv_llm_test_config_t *current,
                          ykv_llm_test_config_t *candidate,
                          ykv_config_input_error_t *error,
                          ykv_config_input_status_t *result)
{
    if (!cJSON_IsArray(headers)) {
        return fail(error, YKV_CONFIG_INPUT_TYPE, "headers", result);
    }
    const int count = cJSON_GetArraySize(headers);
    if (count < 0 || (size_t)count > YKV_LLM_TEST_MAX_HEADERS) {
        return fail(error, YKV_CONFIG_INPUT_LENGTH, "headers", result);
    }
    candidate->header_count = (size_t)count;
    const cJSON *item = NULL;
    size_t index = 0U;
    cJSON_ArrayForEach(item, headers) {
        if (!cJSON_IsObject(item) || index >= YKV_LLM_TEST_MAX_HEADERS) {
            return fail(error, YKV_CONFIG_INPUT_TYPE, "headers", result);
        }
        const cJSON *name = NULL;
        const cJSON *value = NULL;
        int members = 0;
        const cJSON *child = NULL;
        cJSON_ArrayForEach(child, item) {
            if (child->string == NULL) {
                return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "headers", result);
            }
            if (strcmp(child->string, "name") == 0) name = child;
            else if (strcmp(child->string, "value") == 0) value = child;
            else return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "headers", result);
            ++members;
        }
        if (members != 2 || !cJSON_IsString(name) || !cJSON_IsString(value) ||
            name->valuestring == NULL || value->valuestring == NULL) {
            return fail(error, YKV_CONFIG_INPUT_TYPE, "headers", result);
        }
        const size_t name_length = strlen(name->valuestring);
        const size_t value_length = strlen(value->valuestring);
        if (!header_name_valid(name->valuestring, name_length)) {
            return fail(error, YKV_CONFIG_INPUT_AUTH, "header_name", result);
        }
        if (header_name_managed(name->valuestring)) {
            return fail(error, YKV_CONFIG_INPUT_AUTH, "header_name", result);
        }
        for (size_t j = 0U; j < index; ++j) {
            if (header_names_equal(candidate->headers[j].name, name->valuestring)) {
                return fail(error, YKV_CONFIG_INPUT_AUTH, "header_name", result);
            }
        }
        ykv_llm_test_header_t *destination = &candidate->headers[index];
        if (!copy_string(destination->name, sizeof(destination->name),
                         name->valuestring, name_length)) {
            return fail(error, YKV_CONFIG_INPUT_LENGTH, "header_name", result);
        }
        if (value_length == 0U) {
            const ykv_llm_test_header_t *old = find_header(current, name->valuestring);
            if (old == NULL || !header_value_valid(old->value, strlen(old->value))) {
                return fail(error, YKV_CONFIG_INPUT_AUTH, "header_value", result);
            }
            (void)copy_string(destination->value, sizeof(destination->value),
                              old->value, strlen(old->value));
        } else {
            if (!header_value_valid(value->valuestring, value_length)) {
                return fail(error, YKV_CONFIG_INPUT_AUTH, "header_value", result);
            }
            (void)copy_string(destination->value, sizeof(destination->value),
                              value->valuestring, value_length);
        }
        ++index;
    }
    return true;
}

static bool extra_type_parse(const char *text, uint8_t *type)
{
    if (strcmp(text, "string") == 0) *type = YKV_LLM_TEST_EXTRA_STRING;
    else if (strcmp(text, "number") == 0) *type = YKV_LLM_TEST_EXTRA_NUMBER;
    else if (strcmp(text, "boolean") == 0) *type = YKV_LLM_TEST_EXTRA_BOOLEAN;
    else if (strcmp(text, "json") == 0) *type = YKV_LLM_TEST_EXTRA_JSON;
    else return false;
    return true;
}

static bool apply_extras(const cJSON *extras, ykv_llm_test_config_t *candidate,
                         ykv_config_input_error_t *error,
                         ykv_config_input_status_t *result)
{
    if (!cJSON_IsArray(extras)) {
        return fail(error, YKV_CONFIG_INPUT_TYPE, "extras", result);
    }
    const int count = cJSON_GetArraySize(extras);
    if (count < 0 || (size_t)count > YKV_LLM_TEST_MAX_EXTRAS) {
        return fail(error, YKV_CONFIG_INPUT_LENGTH, "extras", result);
    }
    const cJSON *item = NULL;
    size_t index = 0U;
    candidate->extra_count = 0U;
    cJSON_ArrayForEach(item, extras) {
        if (!cJSON_IsObject(item) || index >= YKV_LLM_TEST_MAX_EXTRAS) {
            return fail(error, YKV_CONFIG_INPUT_TYPE, "extras", result);
        }
        const cJSON *name = NULL;
        const cJSON *type = NULL;
        const cJSON *value = NULL;
        int members = 0;
        const cJSON *child = NULL;
        cJSON_ArrayForEach(child, item) {
            if (child->string == NULL) {
                return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "extras", result);
            }
            if (strcmp(child->string, "name") == 0) name = child;
            else if (strcmp(child->string, "type") == 0) type = child;
            else if (strcmp(child->string, "value") == 0) value = child;
            else return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "extras", result);
            ++members;
        }
        if (members != 3 || !cJSON_IsString(name) || !cJSON_IsString(type) ||
            !cJSON_IsString(value) || name->valuestring == NULL ||
            type->valuestring == NULL || value->valuestring == NULL) {
            return fail(error, YKV_CONFIG_INPUT_TYPE, "extras", result);
        }
        uint8_t parsed_type = 0U;
        if (!extra_type_parse(type->valuestring, &parsed_type)) {
            return fail(error, YKV_CONFIG_INPUT_TYPE, "extras", result);
        }
        const size_t name_length = strlen(name->valuestring);
        if (!ykv_llm_test_extra_name_valid(name->valuestring) ||
            ykv_llm_test_extra_reserved(name->valuestring)) {
            return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "extras", result);
        }
        if (!ykv_llm_test_extra_value_valid(parsed_type, value->valuestring)) {
            return fail(error, parsed_type == YKV_LLM_TEST_EXTRA_NUMBER
                                   ? YKV_CONFIG_INPUT_NUMBER : YKV_CONFIG_INPUT_TYPE,
                        "extras", result);
        }
        for (size_t j = 0U; j < index; ++j) {
            if (header_names_equal(candidate->extras[j].name, name->valuestring)) {
                return fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "extras", result);
            }
        }
        ykv_llm_test_extra_t *destination = &candidate->extras[index];
        if (!copy_string(destination->name, sizeof(destination->name),
                         name->valuestring, name_length) ||
            !copy_string(destination->value, sizeof(destination->value),
                         value->valuestring, strlen(value->valuestring))) {
            return fail(error, YKV_CONFIG_INPUT_LENGTH, "extras", result);
        }
        destination->type = parsed_type;
        ++index;
    }
    candidate->extra_count = index;
    return true;
}

static bool config_clone(const ykv_llm_test_config_t *source,
                         ykv_llm_test_config_t *destination)
{
    if (source == NULL || destination == NULL) return false;
    if (destination == source) return true;
    prompt_release(destination);
    *destination = *source;
    destination->system_prompt = NULL;
    destination->system_prompt_length = 0U;
    if (source->system_prompt == NULL) return true;
    const size_t length = strlen(source->system_prompt);
    char *copy = (char *)malloc(length + 1U);
    if (copy == NULL) {
        /* Keep the destination valid (its non-prompt fields were copied)
         * rather than leaving ownership fields pointing at source. */
        return false;
    }
    memcpy(copy, source->system_prompt, length + 1U);
    destination->system_prompt = copy;
    destination->system_prompt_length = length;
    return true;
}

/* Copy every field except the heap-owned prompt. During POST validation the
 * old prompt stays owned by `current`; the new prompt is transferred from the
 * parser only once, and an omitted prompt is copied at adoption time. This
 * avoids holding an extra full-length prompt clone while the request body and
 * parsed JSON string are both still resident. */
static void copy_config_without_prompt(const ykv_llm_test_config_t *source,
                                       ykv_llm_test_config_t *destination)
{
    *destination = *source;
    destination->system_prompt = NULL;
    destination->system_prompt_length = 0U;
}

static bool restore_candidate(const ykv_llm_test_config_t *current,
                              ykv_llm_test_config_t *candidate)
{
    if (current == NULL || candidate == NULL) return false;
    if (candidate == current) return true;
    if (config_clone(current, candidate)) return true;
    ykv_llm_test_wipe(candidate);
    ykv_llm_test_defaults(candidate);
    return false;
}

static void adopt_config(ykv_llm_test_config_t *destination,
                         ykv_llm_test_config_t *source)
{
    if (destination == NULL || source == NULL || destination == source) return;
    prompt_release(destination);
    *destination = *source;
    source->system_prompt = NULL;
    source->system_prompt_length = 0U;
    wipe(source, sizeof(*source));
}

static ykv_config_input_status_t apply_json_internal(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, bool relax_timeout, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error)
{
    if (error != NULL) {
        error->status = YKV_CONFIG_INPUT_OK;
        error->field = NULL;
    }
    if (current == NULL || body == NULL || candidate == NULL ||
        body_length == 0U || body_length > YKV_LLM_TEST_JSON_MAX) {
        const ykv_config_input_status_t status = body_length > YKV_LLM_TEST_JSON_MAX
                                                     ? YKV_CONFIG_INPUT_TOO_LARGE
                                                     : YKV_CONFIG_INPUT_JSON;
        if (error != NULL) {
            error->status = status;
            error->field = "body";
        }
        (void)restore_candidate(current, candidate);
        return status;
    }
    /* Heap-owned: ykv_llm_test_config_t is over 4 KiB (8 headers and 8
     * extras), and the HTTP task stack is 12 KiB. Keeping it off the stack
     * avoids overflow during store load or panel POST validation. */
    ykv_llm_test_config_t *scratch =
        (ykv_llm_test_config_t *)malloc(sizeof(*scratch));
    if (scratch == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = NULL;
        }
        (void)restore_candidate(current, candidate);
        return YKV_CONFIG_INPUT_MEMORY;
    }
    copy_config_without_prompt(current, scratch);
    /* Parse the caller's already-bounded buffer in place. cJSON is told the
     * exact length; trailing whitespace is checked below so no second copy of
     * the POST/record body is needed. */
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(body, body_length, &end, false);
    ykv_config_input_status_t result = YKV_CONFIG_INPUT_OK;
    /* ParseWithLengthOpts in non-null-terminated mode reports the offset
     * immediately after the parsed value; require a real object, no embedded
     * NUL anywhere in the length-bounded body (cJSON treats a NUL in a string
     * as a terminator), and only JSON whitespace to the end. */
    if (root == NULL || end == NULL ||
        memchr(body, '\0', body_length) != NULL ||
        !json_trailing_whitespace_only(body, body_length, end) ||
        !cJSON_IsObject(root)) {
        fail(error, YKV_CONFIG_INPUT_JSON, NULL, &result);
    }

    bool seen_schema = false;
    bool seen_url = false, seen_model = false, seen_voice = false;
    bool seen_language = false, seen_timeout = false, seen_headers = false;
    bool seen_silence = false, seen_extras = false;
    bool seen_system_prompt = false;
    const cJSON *child = NULL;
    if (result == YKV_CONFIG_INPUT_OK) cJSON_ArrayForEach(child, root) {
        if (child->string == NULL) {
            fail(error, YKV_CONFIG_INPUT_JSON, NULL, &result);
            break;
        }
        if (strcmp(child->string, "schema") == 0) {
            if (seen_schema) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "schema", &result); break; }
            seen_schema = true;
            if (!cJSON_IsNumber(child) || child->valuedouble != YKV_LLM_TEST_SCHEMA_VERSION) {
                fail(error, YKV_CONFIG_INPUT_NUMBER, "schema", &result);
                break;
            }
        } else if (strcmp(child->string, "base_url") == 0) {
            if (seen_url) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "base_url", &result); break; }
            seen_url = true;
            if (!cJSON_IsString(child) || child->valuestring == NULL) {
                fail(error, YKV_CONFIG_INPUT_TYPE, "base_url", &result); break;
            }
            const size_t length = strlen(child->valuestring);
            if (length == 0U || length > YKV_LLM_TEST_URL_MAX ||
                !copy_string(scratch->base_url, sizeof(scratch->base_url),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "base_url", &result); break;
            }
            if (!ykv_config_valid_base_url(scratch->base_url, allow_insecure_http)) {
                fail(error, YKV_CONFIG_INPUT_URL, "base_url", &result); break;
            }
        } else if (strcmp(child->string, "model_id") == 0) {
            if (seen_model) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "model_id", &result); break; }
            seen_model = true;
            if (!cJSON_IsString(child) || child->valuestring == NULL) {
                fail(error, YKV_CONFIG_INPUT_TYPE, "model_id", &result); break;
            }
            const size_t length = strlen(child->valuestring);
            if (!visible_text(child->valuestring, length) ||
                !copy_string(scratch->model_id, sizeof(scratch->model_id),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "model_id", &result); break;
            }
        } else if (strcmp(child->string, "voice_id") == 0) {
            if (seen_voice) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "voice_id", &result); break; }
            seen_voice = true;
            if (!cJSON_IsString(child) || child->valuestring == NULL) {
                fail(error, YKV_CONFIG_INPUT_TYPE, "voice_id", &result); break;
            }
            const size_t length = strlen(child->valuestring);
            if ((length > 0U && !visible_text(child->valuestring, length)) ||
                !copy_string(scratch->voice_id, sizeof(scratch->voice_id),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "voice_id", &result); break;
            }
        } else if (strcmp(child->string, "language") == 0) {
            if (seen_language) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "language", &result); break; }
            seen_language = true;
            if (!cJSON_IsString(child) || child->valuestring == NULL) {
                fail(error, YKV_CONFIG_INPUT_TYPE, "language", &result); break;
            }
            const size_t length = strlen(child->valuestring);
            if (!visible_text(child->valuestring, length) ||
                !copy_string(scratch->language, sizeof(scratch->language),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "language", &result); break;
            }
        } else if (strcmp(child->string, "timeout_s") == 0) {
            if (seen_timeout) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "timeout_s", &result); break; }
            seen_timeout = true;
            const double timeout_max = relax_timeout
                ? (double)YKV_LLM_TEST_TIMEOUT_MAX
                : (double)YKV_LLM_TEST_PANEL_TIMEOUT_MAX;
            if (!cJSON_IsNumber(child) || child->valuedouble < 1.0 ||
                child->valuedouble > timeout_max ||
                child->valuedouble != (double)(int)child->valuedouble) {
                fail(error, YKV_CONFIG_INPUT_NUMBER, "timeout_s", &result); break;
            }
            scratch->timeout_s = (uint16_t)child->valuedouble;
        } else if (strcmp(child->string, "silence_ms") == 0) {
            if (seen_silence) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "silence_ms", &result); break; }
            seen_silence = true;
            if (!cJSON_IsNumber(child) ||
                child->valuedouble < (double)YKV_LLM_TEST_SILENCE_MIN_MS ||
                child->valuedouble > (double)YKV_LLM_TEST_SILENCE_MAX_MS ||
                child->valuedouble != (double)(int)child->valuedouble) {
                fail(error, YKV_CONFIG_INPUT_NUMBER, "silence_ms", &result); break;
            }
            scratch->silence_ms = (uint16_t)child->valuedouble;
        } else if (strcmp(child->string, "headers") == 0) {
            if (seen_headers) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "headers", &result); break; }
            seen_headers = true;
            if (!apply_headers(child, current, scratch, error, &result)) break;
        } else if (strcmp(child->string, "extras") == 0) {
            if (seen_extras) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "extras", &result); break; }
            seen_extras = true;
            if (!apply_extras(child, scratch, error, &result)) break;
        } else if (strcmp(child->string, "system_prompt") == 0) {
            if (seen_system_prompt) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "system_prompt", &result); break; }
            seen_system_prompt = true;
            if (!cJSON_IsString(child) || child->valuestring == NULL) {
                fail(error, YKV_CONFIG_INPUT_TYPE, "system_prompt", &result); break;
            }
            if (!ykv_llm_test_system_prompt_valid(child->valuestring)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "system_prompt", &result); break;
            }
            const size_t length = strlen(child->valuestring);
            char *prompt = NULL;
            if (length > 0U) {
                /* Transfer ownership out of the parsed tree instead of
                 * allocating and copying a second full-length prompt. */
                prompt = child->valuestring;
                ((cJSON *)child)->valuestring = NULL;
            }
            prompt_release(scratch);
            scratch->system_prompt = prompt;
            scratch->system_prompt_length = length;
        } else {
            fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown", &result);
            break;
        }
    }
    if (root != NULL) cJSON_Delete(root);
    if (result != YKV_CONFIG_INPUT_OK) {
        ykv_llm_test_wipe(scratch);
        free(scratch);
        (void)restore_candidate(current, candidate);
        return result;
    }
    if ((!relax_timeout && scratch->timeout_s > YKV_LLM_TEST_PANEL_TIMEOUT_MAX) ||
        !ykv_llm_test_config_valid(scratch, allow_insecure_http)) {
        const bool bad_timeout =
            !relax_timeout && scratch->timeout_s > YKV_LLM_TEST_PANEL_TIMEOUT_MAX;
        const bool missing_url = scratch->base_url[0] == '\0';
        const bool missing_model = scratch->model_id[0] == '\0';
        ykv_llm_test_wipe(scratch);
        free(scratch);
        (void)restore_candidate(current, candidate);
        const ykv_config_input_status_t status = bad_timeout
            ? YKV_CONFIG_INPUT_NUMBER
            : ((missing_url || missing_model) ? YKV_CONFIG_INPUT_INCOMPLETE
                                              : YKV_CONFIG_INPUT_AUTH);
        if (error != NULL) {
            error->status = status;
            error->field = bad_timeout ? "timeout_s" :
                           missing_url ? "base_url" :
                           missing_model ? "model_id" : "headers";
        }
        return status;
    }
    /* Omitting system_prompt keeps the previous prompt. When candidate aliases
     * current (stored-record parse) the existing prompt can simply be moved
     * through scratch; otherwise duplicate it only now, after the parse tree
     * and any transferred new prompt are the only large allocations left. */
    if (!seen_system_prompt && current->system_prompt != NULL) {
        if (candidate == current) {
            scratch->system_prompt = current->system_prompt;
            scratch->system_prompt_length = current->system_prompt_length;
            ((ykv_llm_test_config_t *)current)->system_prompt = NULL;
            ((ykv_llm_test_config_t *)current)->system_prompt_length = 0U;
        } else {
            const size_t keep_length = strlen(current->system_prompt);
            char *keep = (char *)malloc(keep_length + 1U);
            if (keep == NULL) {
                ykv_llm_test_wipe(scratch);
                free(scratch);
                (void)restore_candidate(current, candidate);
                if (error != NULL) {
                    error->status = YKV_CONFIG_INPUT_MEMORY;
                    error->field = NULL;
                }
                return YKV_CONFIG_INPUT_MEMORY;
            }
            memcpy(keep, current->system_prompt, keep_length + 1U);
            scratch->system_prompt = keep;
            scratch->system_prompt_length = keep_length;
        }
    }
    adopt_config(candidate, scratch);
    ykv_llm_test_wipe(scratch);
    free(scratch);
    return YKV_CONFIG_INPUT_OK;
}

ykv_config_input_status_t ykv_llm_test_apply_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error)
{
    return apply_json_internal(current, body, body_length, allow_insecure_http,
                               false, candidate, error);
}

ykv_config_input_status_t ykv_llm_test_apply_stored_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error)
{
    return apply_json_internal(current, body, body_length, allow_insecure_http,
                               true, candidate, error);
}

/* Direct, allocation-free JSON writer for the stored and public config views.
 * Wiring cJSON trees here previously duplicated the whole system prompt in the
 * tree and again in the printed buffer (and sized the result with a growing
 * cJSON print buffer), pushing a ~17.5 KiB prompt over the device's largest
 * free heap block. Counting and writing share one pass with no heap use. */
typedef struct {
    char *output;
    size_t capacity;
    size_t used;
    bool ok;
} config_json_writer_t;

static void config_json_begin(config_json_writer_t *writer, char *output,
                              size_t capacity)
{
    writer->output = output;
    writer->capacity = capacity;
    writer->used = 0U;
    writer->ok = output == NULL || capacity != 0U;
}

static void config_json_text_n(config_json_writer_t *writer, const char *text,
                               size_t length)
{
    if (!writer->ok) return;
    if (length > SIZE_MAX - writer->used) { writer->ok = false; return; }
    if (writer->output != NULL) {
        if (writer->used + length >= writer->capacity) {
            writer->ok = false;
            return;
        }
        memcpy(writer->output + writer->used, text, length);
    }
    writer->used += length;
}

static void config_json_text(config_json_writer_t *writer, const char *text)
{
    config_json_text_n(writer, text, strlen(text));
}

static void config_json_char(config_json_writer_t *writer, char c)
{
    if (!writer->ok) return;
    if (writer->used == SIZE_MAX) { writer->ok = false; return; }
    if (writer->output != NULL) {
        if (writer->used + 1U >= writer->capacity) {
            writer->ok = false;
            return;
        }
        writer->output[writer->used] = c;
    }
    ++writer->used;
}

static void config_json_string_n(config_json_writer_t *writer, const char *text,
                                 size_t length)
{
    static const char hex[] = "0123456789abcdef";
    config_json_char(writer, '"');
    for (size_t i = 0U; i < length && writer->ok; ++i) {
        const unsigned char c = (unsigned char)text[i];
        switch (c) {
        case '"': config_json_text(writer, "\\\""); break;
        case '\\': config_json_text(writer, "\\\\"); break;
        case '\b': config_json_text(writer, "\\b"); break;
        case '\f': config_json_text(writer, "\\f"); break;
        case '\n': config_json_text(writer, "\\n"); break;
        case '\r': config_json_text(writer, "\\r"); break;
        case '\t': config_json_text(writer, "\\t"); break;
        default:
            if (c < 0x20U) {
                char escape[6] = {'\\', 'u', '0', '0',
                                  hex[c >> 4], hex[c & 0x0fU]};
                config_json_text_n(writer, escape, sizeof(escape));
            } else {
                config_json_char(writer, (char)c);
            }
            break;
        }
    }
    config_json_char(writer, '"');
}

static void config_json_string(config_json_writer_t *writer, const char *text)
{
    const char *value = text != NULL ? text : "";
    config_json_string_n(writer, value, strlen(value));
}

static void config_json_uint(config_json_writer_t *writer, unsigned value)
{
    char text[12];
    (void)snprintf(text, sizeof(text), "%u", value);
    config_json_text(writer, text);
}

static bool write_config_json(const ykv_llm_test_config_t *config,
                              bool public_view, char *output,
                              size_t output_size, size_t *length_out)
{
    if (config == NULL) return false;
    const char *prompt = ykv_llm_test_system_prompt(config);
    if (!ykv_llm_test_system_prompt_valid(prompt)) return false;
    if (config->header_count > YKV_LLM_TEST_MAX_HEADERS ||
        config->extra_count > YKV_LLM_TEST_MAX_EXTRAS) return false;
    if (output != NULL && output_size == 0U) return false;
    config_json_writer_t writer;
    config_json_begin(&writer, output, output_size);
    config_json_text(&writer, "{\"schema\":");
    config_json_uint(&writer, YKV_LLM_TEST_SCHEMA_VERSION);
    config_json_text(&writer, ",\"base_url\":");
    config_json_string(&writer, config->base_url);
    config_json_text(&writer, ",\"model_id\":");
    config_json_string(&writer, config->model_id);
    if (public_view || config->voice_id[0] != '\0') {
        config_json_text(&writer, ",\"voice_id\":");
        config_json_string(&writer, config->voice_id);
    }
    config_json_text(&writer, ",\"language\":");
    config_json_string(&writer, config->language);
    config_json_text(&writer, ",\"system_prompt\":");
    config_json_string(&writer, prompt);
    config_json_text(&writer, ",\"timeout_s\":");
    config_json_uint(&writer, config->timeout_s);
    config_json_text(&writer, ",\"silence_ms\":");
    config_json_uint(&writer, config->silence_ms);
    config_json_text(&writer, ",\"headers\":[");
    for (size_t i = 0U; i < config->header_count && writer.ok; ++i) {
        if (i != 0U) config_json_char(&writer, ',');
        if (public_view) {
            config_json_string(&writer, config->headers[i].name);
        } else {
            config_json_text(&writer, "{\"name\":");
            config_json_string(&writer, config->headers[i].name);
            config_json_text(&writer, ",\"value\":");
            config_json_string(&writer, config->headers[i].value);
            config_json_char(&writer, '}');
        }
    }
    config_json_text(&writer, "],\"extras\":[");
    for (size_t i = 0U; i < config->extra_count && writer.ok; ++i) {
        const uint8_t type = config->extras[i].type;
        if (type > YKV_LLM_TEST_EXTRA_JSON) { writer.ok = false; break; }
        static const char *const type_names[] = {"string", "number", "boolean", "json"};
        if (i != 0U) config_json_char(&writer, ',');
        config_json_text(&writer, "{\"name\":");
        config_json_string(&writer, config->extras[i].name);
        config_json_text(&writer, ",\"type\":");
        config_json_string(&writer, type_names[type]);
        config_json_text(&writer, ",\"value\":");
        config_json_string(&writer, config->extras[i].value);
        config_json_char(&writer, '}');
    }
    config_json_char(&writer, ']');
    if (public_view) {
        const bool configured = config->base_url[0] != '\0' &&
                                config->model_id[0] != '\0';
        config_json_text(&writer, ",\"configured\":");
        config_json_text(&writer, configured ? "true" : "false");
    }
    config_json_char(&writer, '}');
    if (!writer.ok) return false;
    if (output != NULL) output[writer.used] = '\0';
    if (length_out != NULL) *length_out = writer.used;
    return true;
}

size_t ykv_llm_test_json_size(const ykv_llm_test_config_t *config,
                              bool public_view)
{
    size_t length = 0U;
    if (!write_config_json(config, public_view, NULL, 0U, &length)) return 0U;
    if (length == SIZE_MAX) return 0U;
    return length + 1U;
}

bool ykv_llm_test_encode_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    if (output == NULL) return false;
    return write_config_json(config, false, output, output_size, NULL);
}

bool ykv_llm_test_public_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    if (output == NULL) return false;
    return write_config_json(config, true, output, output_size, NULL);
}

static bool parse_prompt(const char *body, size_t body_length,
                         char *output, size_t output_size)
{
    if (body == NULL || output == NULL || output_size == 0U ||
        body_length == 0U) return false;
    output[0] = '\0';
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(body, body_length, &end, false);
    bool ok = false;
    if (root != NULL && end != NULL &&
        memchr(body, '\0', body_length) == NULL) {
        if (json_trailing_whitespace_only(body, body_length, end) &&
            cJSON_IsObject(root)) {
            const cJSON *input = NULL;
            int members = 0;
            const cJSON *child = NULL;
            cJSON_ArrayForEach(child, root) {
                if (child->string != NULL && strcmp(child->string, "input") == 0) input = child;
                ++members;
            }
            if (members == 1 && cJSON_IsString(input) && input->valuestring != NULL) {
                const size_t length = strlen(input->valuestring);
                if (length > 0U && length < output_size) {
                    memcpy(output, input->valuestring, length + 1U);
                    ok = true;
                }
            }
        }
    }
    cJSON_Delete(root);
    return ok;
}

bool ykv_llm_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size)
{
    return parse_prompt(body, body_length, output, output_size);
}

bool ykv_tts_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size)
{
    return parse_prompt(body, body_length, output, output_size);
}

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
    if (copy == NULL) return false;
    memcpy(copy, source->system_prompt, length + 1U);
    destination->system_prompt = copy;
    destination->system_prompt_length = length;
    return true;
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
    ykv_llm_test_defaults(scratch);
    if (!config_clone(current, scratch)) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = NULL;
        }
        ykv_llm_test_wipe(scratch);
        free(scratch);
        (void)restore_candidate(current, candidate);
        return YKV_CONFIG_INPUT_MEMORY;
    }
    char *copy = (char *)malloc(body_length + 1U);
    if (copy == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = NULL;
        }
        ykv_llm_test_wipe(scratch);
        free(scratch);
        (void)restore_candidate(current, candidate);
        return YKV_CONFIG_INPUT_MEMORY;
    }
    memcpy(copy, body, body_length);
    copy[body_length] = '\0';
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(copy, body_length + 1U, &end, true);
    ykv_config_input_status_t result = YKV_CONFIG_INPUT_OK;
    if (root == NULL || !cJSON_IsObject(root)) {
        fail(error, YKV_CONFIG_INPUT_JSON, NULL, &result);
    }
    bool seen_url = false, seen_model = false, seen_voice = false;
    bool seen_language = false, seen_timeout = false, seen_headers = false;
    bool seen_silence = false, seen_extras = false;
    bool seen_system_prompt = false;
    const cJSON *child = NULL;
    cJSON_ArrayForEach(child, root) {
        if (child->string == NULL) {
            fail(error, YKV_CONFIG_INPUT_JSON, NULL, &result);
            break;
        }
        if (strcmp(child->string, "schema") == 0) {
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
                prompt = (char *)malloc(length + 1U);
                if (prompt == NULL) {
                    fail(error, YKV_CONFIG_INPUT_MEMORY, NULL, &result); break;
                }
                memcpy(prompt, child->valuestring, length + 1U);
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
    memset(copy, 0, body_length + 1U);
    free(copy);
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

static bool add_extras_json(cJSON *root, const ykv_llm_test_config_t *config)
{
    static const char *const type_names[] = {"string", "number", "boolean", "json"};
    if (config->extra_count > YKV_LLM_TEST_MAX_EXTRAS) return false;
    cJSON *extras = cJSON_CreateArray();
    if (extras == NULL) return false;
    for (size_t i = 0U; i < config->extra_count; ++i) {
        const uint8_t type = config->extras[i].type;
        if (type >= sizeof(type_names) / sizeof(type_names[0])) {
            cJSON_Delete(extras);
            return false;
        }
        cJSON *item = cJSON_CreateObject();
        if (item == NULL ||
            cJSON_AddStringToObject(item, "name", config->extras[i].name) == NULL ||
            cJSON_AddStringToObject(item, "type", type_names[type]) == NULL ||
            cJSON_AddStringToObject(item, "value", config->extras[i].value) == NULL) {
            cJSON_Delete(item);
            cJSON_Delete(extras);
            return false;
        }
        cJSON_AddItemToArray(extras, item);
    }
    if (cJSON_AddItemToObject(root, "extras", extras) == false) {
        cJSON_Delete(extras);
        return false;
    }
    return true;
}

static cJSON *build_config_json(const ykv_llm_test_config_t *config,
                                bool public_view)
{
    if (config == NULL) return NULL;
    const char *prompt = ykv_llm_test_system_prompt(config);
    if (!ykv_llm_test_system_prompt_valid(prompt)) return NULL;
    cJSON *root = cJSON_CreateObject();
    cJSON *headers = cJSON_CreateArray();
    if (root == NULL || headers == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(headers);
        return NULL;
    }
    bool ok = cJSON_AddNumberToObject(root, "schema", YKV_LLM_TEST_SCHEMA_VERSION) != NULL &&
              cJSON_AddStringToObject(root, "base_url", config->base_url) != NULL &&
              cJSON_AddStringToObject(root, "model_id", config->model_id) != NULL;
    if (ok && !public_view && config->voice_id[0] != '\0') {
        ok = cJSON_AddStringToObject(root, "voice_id", config->voice_id) != NULL;
    }
    if (ok && public_view) {
        ok = cJSON_AddStringToObject(root, "voice_id", config->voice_id) != NULL;
    }
    ok = ok && cJSON_AddStringToObject(root, "language", config->language) != NULL &&
         cJSON_AddStringToObject(root, "system_prompt", prompt) != NULL &&
         cJSON_AddNumberToObject(root, "timeout_s", config->timeout_s) != NULL &&
         cJSON_AddNumberToObject(root, "silence_ms", config->silence_ms) != NULL;
    if (!ok || config->header_count > YKV_LLM_TEST_MAX_HEADERS) {
        cJSON_Delete(root);
        cJSON_Delete(headers);
        return NULL;
    }
    for (size_t i = 0U; i < config->header_count && ok; ++i) {
        if (public_view) {
            ok = cJSON_AddItemToArray(headers,
                cJSON_CreateString(config->headers[i].name)) != false;
        } else {
            cJSON *header = cJSON_CreateObject();
            if (header == NULL ||
                cJSON_AddStringToObject(header, "name", config->headers[i].name) == NULL ||
                cJSON_AddStringToObject(header, "value", config->headers[i].value) == NULL) {
                cJSON_Delete(header);
                ok = false;
                break;
            }
            ok = cJSON_AddItemToArray(headers, header) != false;
        }
    }
    if (!ok) {
        cJSON_Delete(headers);
        cJSON_Delete(root);
        return NULL;
    }
    if (!cJSON_AddItemToObject(root, "headers", headers)) {
        cJSON_Delete(headers);
        cJSON_Delete(root);
        return NULL;
    }
    if (!add_extras_json(root, config)) {
        cJSON_Delete(root);
        return NULL;
    }
    if (public_view) {
        const bool configured = config->base_url[0] != '\0' &&
                                config->model_id[0] != '\0';
        if (cJSON_AddBoolToObject(root, "configured", configured) == NULL) {
            cJSON_Delete(root);
            return NULL;
        }
    }
    return root;
}

size_t ykv_llm_test_json_size(const ykv_llm_test_config_t *config,
                              bool public_view)
{
    cJSON *root = build_config_json(config, public_view);
    if (root == NULL) return 0U;
    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == NULL) return 0U;
    const size_t length = strlen(printed);
    cJSON_free(printed);
    if (length == SIZE_MAX) return 0U;
    return length + 1U;
}

static bool print_config_json(const ykv_llm_test_config_t *config,
                              bool public_view, char *output, size_t output_size)
{
    if (config == NULL || output == NULL || output_size == 0U ||
        output_size > (size_t)INT_MAX - 1U) return false;
    cJSON *root = build_config_json(config, public_view);
    if (root == NULL) return false;
    /* Match cJSON's guard-byte requirement without widening the caller's
     * capacity contract (output_size includes the trailing NUL). */
    const bool ok = cJSON_PrintPreallocated(root, output,
                                            (int)(output_size + 1U), false);
    cJSON_Delete(root);
    return ok;
}

bool ykv_llm_test_encode_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    return print_config_json(config, false, output, output_size);
}

bool ykv_llm_test_public_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    return print_config_json(config, true, output, output_size);
}

static bool parse_prompt(const char *body, size_t body_length,
                         char *output, size_t output_size)
{
    if (body == NULL || output == NULL || output_size == 0U ||
        body_length == 0U) return false;
    output[0] = '\0';
    char *copy = (char *)malloc(body_length + 1U);
    if (copy == NULL) return false;
    memcpy(copy, body, body_length);
    copy[body_length] = '\0';
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(copy, body_length + 1U, &end, true);
    bool ok = false;
    if (root != NULL && cJSON_IsObject(root)) {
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
    cJSON_Delete(root);
    memset(copy, 0, body_length + 1U);
    free(copy);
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

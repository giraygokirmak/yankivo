#include "llm_test_config.h"

#include "cJSON.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wipe(void *memory, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (length-- > 0U) *p++ = 0U;
}

void ykv_llm_test_defaults(ykv_llm_test_config_t *config)
{
    if (config == NULL) return;
    memset(config, 0, sizeof(*config));
    config->schema = YKV_LLM_TEST_SCHEMA_VERSION;
    config->timeout_s = 120U;
    (void)memcpy(config->language, "tr", 3U);
}

void ykv_llm_test_wipe(ykv_llm_test_config_t *config)
{
    if (config != NULL) wipe(config, sizeof(*config));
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

bool ykv_llm_test_config_valid(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http)
{
    if (config == NULL || config->schema != YKV_LLM_TEST_SCHEMA_VERSION ||
        !ykv_config_valid_base_url(config->base_url, allow_insecure_http) ||
        !visible_text(config->model_id, strlen(config->model_id)) ||
        strlen(config->model_id) > YKV_LLM_TEST_MODEL_MAX ||
        !visible_text(config->language, strlen(config->language)) ||
        strlen(config->language) > APP_CONFIG_LANGUAGE_MAX ||
        config->timeout_s < 1U ||
        config->timeout_s > YKV_LLM_TEST_TIMEOUT_MAX ||
        config->header_count > YKV_LLM_TEST_MAX_HEADERS) {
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

ykv_config_input_status_t ykv_llm_test_apply_json(
    const ykv_llm_test_config_t *current, const char *body, size_t body_length,
    bool allow_insecure_http, ykv_llm_test_config_t *candidate,
    ykv_config_input_error_t *error)
{
    if (error != NULL) {
        error->status = YKV_CONFIG_INPUT_OK;
        error->field = NULL;
    }
    if (current == NULL || body == NULL || candidate == NULL ||
        body_length == 0U || body_length > YKV_LLM_TEST_JSON_MAX) {
        if (error != NULL) {
            error->status = body_length > YKV_LLM_TEST_JSON_MAX
                                ? YKV_CONFIG_INPUT_TOO_LARGE : YKV_CONFIG_INPUT_JSON;
            error->field = "body";
        }
        if (candidate != NULL && current != NULL) *candidate = *current;
        return error != NULL ? error->status : YKV_CONFIG_INPUT_JSON;
    }
    *candidate = *current;
    char *copy = (char *)malloc(body_length + 1U);
    if (copy == NULL) {
        if (error != NULL) {
            error->status = YKV_CONFIG_INPUT_MEMORY;
            error->field = NULL;
        }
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
                !copy_string(candidate->base_url, sizeof(candidate->base_url),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "base_url", &result); break;
            }
            if (!ykv_config_valid_base_url(candidate->base_url, allow_insecure_http)) {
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
                !copy_string(candidate->model_id, sizeof(candidate->model_id),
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
                !copy_string(candidate->voice_id, sizeof(candidate->voice_id),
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
                !copy_string(candidate->language, sizeof(candidate->language),
                             child->valuestring, length)) {
                fail(error, YKV_CONFIG_INPUT_LENGTH, "language", &result); break;
            }
        } else if (strcmp(child->string, "timeout_s") == 0) {
            if (seen_timeout) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "timeout_s", &result); break; }
            seen_timeout = true;
            if (!cJSON_IsNumber(child) || child->valuedouble < 1.0 ||
                child->valuedouble > (double)YKV_LLM_TEST_TIMEOUT_MAX ||
                child->valuedouble != (double)(int)child->valuedouble) {
                fail(error, YKV_CONFIG_INPUT_NUMBER, "timeout_s", &result); break;
            }
            candidate->timeout_s = (uint16_t)child->valuedouble;
        } else if (strcmp(child->string, "headers") == 0) {
            if (seen_headers) { fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "headers", &result); break; }
            seen_headers = true;
            if (!apply_headers(child, current, candidate, error, &result)) break;
        } else {
            fail(error, YKV_CONFIG_INPUT_UNKNOWN_FIELD, "unknown", &result);
            break;
        }
    }
    if (root != NULL) cJSON_Delete(root);
    memset(copy, 0, body_length + 1U);
    free(copy);
    if (result != YKV_CONFIG_INPUT_OK) {
        *candidate = *current;
        return result;
    }
    if (!ykv_llm_test_config_valid(candidate, allow_insecure_http)) {
        const bool missing_url = candidate->base_url[0] == '\0';
        const bool missing_model = candidate->model_id[0] == '\0';
        *candidate = *current;
        if (error != NULL) {
            error->status = (missing_url || missing_model)
                                ? YKV_CONFIG_INPUT_INCOMPLETE : YKV_CONFIG_INPUT_AUTH;
            error->field = missing_url ? "base_url" :
                           missing_model ? "model_id" : "headers";
            return error->status;
        }
        return YKV_CONFIG_INPUT_INCOMPLETE;
    }
    return YKV_CONFIG_INPUT_OK;
}

bool ykv_llm_test_encode_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    if (config == NULL || output == NULL || output_size == 0U) return false;
    cJSON *root = cJSON_CreateObject();
    cJSON *headers = cJSON_CreateArray();
    if (root == NULL || headers == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(headers);
        return false;
    }
    (void)cJSON_AddNumberToObject(root, "schema", YKV_LLM_TEST_SCHEMA_VERSION);
    (void)cJSON_AddStringToObject(root, "base_url", config->base_url);
    (void)cJSON_AddStringToObject(root, "model_id", config->model_id);
    if (config->voice_id[0] != '\0') {
        (void)cJSON_AddStringToObject(root, "voice_id", config->voice_id);
    }
    (void)cJSON_AddStringToObject(root, "language", config->language);
    (void)cJSON_AddNumberToObject(root, "timeout_s", config->timeout_s);
    for (size_t i = 0U; i < config->header_count && i < YKV_LLM_TEST_MAX_HEADERS; ++i) {
        cJSON *header = cJSON_CreateObject();
        if (header == NULL) {
            cJSON_Delete(root);
            cJSON_Delete(headers);
            return false;
        }
        (void)cJSON_AddStringToObject(header, "name", config->headers[i].name);
        (void)cJSON_AddStringToObject(header, "value", config->headers[i].value);
        (void)cJSON_AddItemToArray(headers, header);
    }
    (void)cJSON_AddItemToObject(root, "headers", headers);
    const bool ok = cJSON_PrintPreallocated(root, output, (int)output_size, false);
    cJSON_Delete(root);
    return ok;
}

bool ykv_llm_test_public_json(const ykv_llm_test_config_t *config,
                              char *output, size_t output_size)
{
    if (config == NULL || output == NULL || output_size == 0U) return false;
    cJSON *root = cJSON_CreateObject();
    cJSON *headers = cJSON_CreateArray();
    if (root == NULL || headers == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(headers);
        return false;
    }
    (void)cJSON_AddNumberToObject(root, "schema", YKV_LLM_TEST_SCHEMA_VERSION);
    (void)cJSON_AddStringToObject(root, "base_url", config->base_url);
    (void)cJSON_AddStringToObject(root, "model_id", config->model_id);
    (void)cJSON_AddStringToObject(root, "voice_id", config->voice_id);
    (void)cJSON_AddStringToObject(root, "language", config->language);
    (void)cJSON_AddNumberToObject(root, "timeout_s", config->timeout_s);
    for (size_t i = 0U; i < config->header_count && i < YKV_LLM_TEST_MAX_HEADERS; ++i) {
        (void)cJSON_AddItemToArray(headers,
            cJSON_CreateString(config->headers[i].name));
    }
    (void)cJSON_AddItemToObject(root, "headers", headers);
    (void)cJSON_AddBoolToObject(root, "configured",
        config->base_url[0] != '\0' && config->model_id[0] != '\0');
    const bool ok = cJSON_PrintPreallocated(root, output, (int)output_size, false);
    cJSON_Delete(root);
    return ok;
}

static bool parse_prompt_max(const char *body, size_t body_length,
                             char *output, size_t output_size, size_t max_chars)
{
    if (body == NULL || output == NULL || output_size == 0U ||
        body_length == 0U || body_length > APP_CONFIG_POST_MAX) return false;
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
            if (length > 0U && length <= max_chars &&
                length < output_size) {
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
    return parse_prompt_max(body, body_length, output, output_size,
                            YKV_LLM_TEST_PROMPT_MAX);
}

bool ykv_tts_test_parse_prompt(const char *body, size_t body_length,
                               char *output, size_t output_size)
{
    return parse_prompt_max(body, body_length, output, output_size,
                            YKV_TTS_TEST_PROMPT_MAX);
}

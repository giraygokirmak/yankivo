#include "app_config.h"
#include "json_protocol.h"
#include "text_speech.h"

#include <stdio.h>
#include <string.h>
#include "cJSON.h"

const char ykv_stt_multipart_boundary[] = "----ykv-audio-v1";
static unsigned utf8_scalar(const unsigned char *text, size_t remaining,
                            unsigned *codepoint)
{
    if (remaining == 0U) return 0U;
    if (text[0] < 0x80U) {
        *codepoint = text[0];
        return 1U;
    }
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
    *codepoint = value;
    return (unsigned)size;
}

static bool valid_utf8(const char *text, unsigned max_scalars)
{
    if (text == NULL) return false;
    const unsigned char *p = (const unsigned char *)text;
    size_t remaining = strlen(text);
    unsigned scalars = 0U;
    bool meaningful = false;
    while (remaining != 0U) {
        unsigned codepoint;
        const unsigned size = utf8_scalar(p, remaining, &codepoint);
        if (size == 0U || ++scalars > max_scalars) return false;
        if (codepoint > 0x20U && codepoint != 0x7fU &&
            !(codepoint >= 0x21U && codepoint <= 0x2fU) &&
            !(codepoint >= 0x3aU && codepoint <= 0x40U) &&
            !(codepoint >= 0x5bU && codepoint <= 0x60U) &&
            !(codepoint >= 0x7bU && codepoint <= 0x7eU)) meaningful = true;
        p += size;
        remaining -= size;
    }
    return meaningful && scalars != 0U;
}

static bool extra_add(cJSON *root, const ykv_llm_test_extra_t *extra)
{
    if (root == NULL || extra == NULL) return false;
    switch (extra->type) {
    case YKV_LLM_TEST_EXTRA_STRING:
        return cJSON_AddStringToObject(root, extra->name, extra->value) != NULL;
    case YKV_LLM_TEST_EXTRA_NUMBER:
    case YKV_LLM_TEST_EXTRA_BOOLEAN:
    case YKV_LLM_TEST_EXTRA_JSON:
        return cJSON_AddRawToObject(root, extra->name, extra->value) != NULL;
    default:
        return false;
    }
}

size_t ykv_json_write_llm_request(const char *model, const char *system_prompt,
                                  const char *transcript,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity)
{
    if (model == NULL || output == NULL || capacity == 0U ||
        (extras == NULL && extra_count != 0U) ||
        extra_count > YKV_LLM_TEST_MAX_EXTRAS ||
        !valid_utf8(transcript, 1330U)) return 0U;
    const bool has_system = system_prompt != NULL && system_prompt[0] != '\0';
    if (has_system && !ykv_llm_test_system_prompt_valid(system_prompt)) return 0U;
    cJSON *root = cJSON_CreateObject();
    cJSON *messages = cJSON_CreateArray();
    cJSON *message = cJSON_CreateObject();
    cJSON *system_message = has_system ? cJSON_CreateObject() : NULL;
    if (root == NULL || messages == NULL || message == NULL ||
        (has_system && system_message == NULL)) {
        cJSON_Delete(root);
        cJSON_Delete(messages);
        cJSON_Delete(message);
        cJSON_Delete(system_message);
        return 0U;
    }
    cJSON_AddStringToObject(root, "model", model);
    if (has_system) {
        cJSON_AddStringToObject(system_message, "role", "system");
        cJSON_AddStringToObject(system_message, "content", system_prompt);
        cJSON_AddItemToArray(messages, system_message);
    }
    cJSON_AddStringToObject(message, "role", "user");
    cJSON_AddStringToObject(message, "content", transcript);
    cJSON_AddItemToArray(messages, message);
    cJSON_AddItemToObject(root, "messages", messages);
    cJSON_AddFalseToObject(root, "stream");
    for (size_t i = 0U; i < extra_count; ++i) {
        if (!extra_add(root, &extras[i])) {
            cJSON_Delete(root);
            return 0U;
        }
    }
    const bool ok = cJSON_PrintPreallocated(root, output, (int)capacity, false);
    cJSON_Delete(root);
    return ok ? strlen(output) : 0U;
}

bool ykv_json_extract_stt_text(const char *input, size_t length,
                               char *output, size_t capacity)
{
    if (input == NULL || output == NULL || capacity < 2U || length == 0U) return false;
    output[0] = '\0';
    cJSON *root = cJSON_ParseWithLengthOpts(input, length + 1U, NULL, true);
    if (root == NULL || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
    /* The transcript is stored and shown as one JSON-safe line: control
     * characters, zero-width marks and invalid UTF-8 bytes are removed before
     * the text can reach the panel or the LLM request. */
    const bool ok = cJSON_IsString(text) && text->valuestring != NULL &&
                    ykv_text_json_safe(text->valuestring, output, capacity);
    if (!ok) {
        output[0] = '\0';
    }
    cJSON_Delete(root);
    return ok;
}

bool ykv_json_extract_llm_answer(const char *input, size_t length,
                                 char *output, size_t capacity,
                                 unsigned max_unicode_scalars)
{
    if (input == NULL || output == NULL || capacity < 2U || length == 0U) return false;
    output[0] = '\0';
    cJSON *root = cJSON_ParseWithLengthOpts(input, length + 1U, NULL, true);
    if (root == NULL || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    const cJSON *choice = cJSON_GetArrayItem(choices, 0);
    const cJSON *message = cJSON_IsObject(choice)
                               ? cJSON_GetObjectItemCaseSensitive(choice, "message") : NULL;
    const cJSON *content = cJSON_IsObject(message)
                               ? cJSON_GetObjectItemCaseSensitive(message, "content") : NULL;
    const cJSON *finish = cJSON_IsObject(choice)
                                ? cJSON_GetObjectItemCaseSensitive(choice, "finish_reason") : NULL;
    const bool bad_tool = (cJSON_IsObject(message) &&
        (cJSON_GetObjectItemCaseSensitive(message, "tool_calls") != NULL ||
         cJSON_GetObjectItemCaseSensitive(message, "tool_call_id") != NULL ||
         cJSON_GetObjectItemCaseSensitive(message, "function_call") != NULL)) ||
        (cJSON_IsObject(choice) &&
         (cJSON_GetObjectItemCaseSensitive(choice, "tool_calls") != NULL ||
          cJSON_GetObjectItemCaseSensitive(choice, "function_call") != NULL)) ||
        (cJSON_IsString(finish) && finish->valuestring != NULL &&
         (strcmp(finish->valuestring, "tool_calls") == 0 ||
          strcmp(finish->valuestring, "function_call") == 0));
    const bool shape = cJSON_IsArray(choices) && cJSON_GetArraySize(choices) == 1 &&
                       cJSON_IsObject(choice) && cJSON_IsObject(message) && !bad_tool &&
                       cJSON_IsString(content) && content->valuestring != NULL &&
                       strlen(content->valuestring) < capacity &&
                       valid_utf8(content->valuestring, max_unicode_scalars);
    if (shape) {
        const size_t n = strlen(content->valuestring);
        memcpy(output, content->valuestring, n + 1U);
    } else {
        output[0] = '\0';
    }
    cJSON_Delete(root);
    return shape;
}

static bool stream_bad_tool(const cJSON *item)
{
    return cJSON_IsObject(item) &&
           (cJSON_GetObjectItemCaseSensitive(item, "tool_calls") != NULL ||
            cJSON_GetObjectItemCaseSensitive(item, "function_call") != NULL);
}

bool ykv_json_llm_text_valid(const char *text, unsigned max_unicode_scalars)
{
    return text != NULL && valid_utf8(text, max_unicode_scalars);
}

ykv_llm_sse_line_status_t ykv_json_feed_llm_sse_line(
    const char *line, size_t length, char *output, size_t capacity, size_t *used)
{
    if (line == NULL || output == NULL || used == NULL || capacity < 2U ||
        *used >= capacity) return YKV_LLM_SSE_INVALID;
    if (length < 5U || memcmp(line, "data:", 5U) != 0) return YKV_LLM_SSE_IGNORE;
    size_t start = 5U;
    if (start < length && line[start] == ' ') ++start;
    const size_t payload_length = length - start;
    if (payload_length == 6U && memcmp(line + start, "[DONE]", 6U) == 0) {
        return YKV_LLM_SSE_DONE;
    }
    if (payload_length == 0U) return YKV_LLM_SSE_INVALID;
    const char *parse_end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(line + start, payload_length,
                                            &parse_end, false);
    bool ok = true;
    if (root != NULL && parse_end != NULL) {
        const char *tail = parse_end;
        const char *const limit = line + length;
        while (tail < limit && (*tail == ' ' || *tail == '\t' || *tail == '\r')) {
            ++tail;
        }
        if (tail != limit) ok = false;
    }
    if (root == NULL || !cJSON_IsObject(root) || !ok) {
        cJSON_Delete(root);
        return YKV_LLM_SSE_INVALID;
    }
    const cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    if (cJSON_IsArray(choices)) {
        const int count = cJSON_GetArraySize(choices);
        if (count == 1) {
            const cJSON *choice = cJSON_GetArrayItem(choices, 0);
            const cJSON *delta = cJSON_IsObject(choice)
                ? cJSON_GetObjectItemCaseSensitive(choice, "delta") : NULL;
            const cJSON *message = cJSON_IsObject(choice)
                ? cJSON_GetObjectItemCaseSensitive(choice, "message") : NULL;
            const cJSON *part = cJSON_IsObject(delta) ? delta :
                                cJSON_IsObject(message) ? message : NULL;
            if (!cJSON_IsObject(choice) || part == NULL ||
                stream_bad_tool(choice) || stream_bad_tool(part)) {
                ok = false;
            } else {
                const cJSON *content =
                    cJSON_GetObjectItemCaseSensitive(part, "content");
                if (content != NULL && !cJSON_IsNull(content)) {
                    if (!cJSON_IsString(content) || content->valuestring == NULL) {
                        ok = false;
                    } else {
                        const size_t add = strlen(content->valuestring);
                        if (add >= capacity - *used) {
                            ok = false;
                        } else if (add > 0U) {
                            memcpy(output + *used, content->valuestring, add);
                            *used += add;
                            output[*used] = '\0';
                        }
                    }
                }
            }
        } else if (count != 0) {
            ok = false;
        }
    }
    cJSON_Delete(root);
    return ok ? YKV_LLM_SSE_EVENT : YKV_LLM_SSE_INVALID;
}

bool ykv_json_extract_llm_sse_answer(const char *input, size_t length,
                                     char *output, size_t capacity,
                                     unsigned max_unicode_scalars)
{
    if (input == NULL || output == NULL || capacity < 2U || length == 0U) return false;
    output[0] = '\0';
    size_t used = 0U;
    size_t position = 0U;
    while (position < length) {
        size_t end = position;
        while (end < length && input[end] != '\n') ++end;
        size_t line_end = end;
        if (line_end > position && input[line_end - 1U] == '\r') --line_end;
        const ykv_llm_sse_line_status_t status = ykv_json_feed_llm_sse_line(
            input + position, line_end - position, output, capacity, &used);
        if (status == YKV_LLM_SSE_INVALID) {
            output[0] = '\0';
            return false;
        }
        if (status == YKV_LLM_SSE_DONE) break;
        position = end == length ? length : end + 1U;
    }
    if (used == 0U || !valid_utf8(output, max_unicode_scalars)) {
        output[0] = '\0';
        return false;
    }
    return true;
}

bool ykv_json_extract_llm_answer_auto(const char *input, size_t length,
                                      char *output, size_t capacity,
                                      unsigned max_unicode_scalars)
{
    if (input == NULL || output == NULL || capacity < 2U || length == 0U) return false;
    size_t start = 0U;
    while (start < length && (input[start] == ' ' || input[start] == '\t' ||
                              input[start] == '\r' || input[start] == '\n')) {
        ++start;
    }
    if (start >= length) return false;
    if (input[start] == '{') {
        return ykv_json_extract_llm_answer(input, length, output, capacity,
                                           max_unicode_scalars);
    }
    return ykv_json_extract_llm_sse_answer(input, length, output, capacity,
                                           max_unicode_scalars);
}

size_t ykv_json_write_tts_request(const char *model, const char *voice,
                                  const char *text, unsigned speed_x100,
                                  unsigned max_chars,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity)
{
    if (model == NULL || voice == NULL || output == NULL || max_chars == 0U ||
        !valid_utf8(text, max_chars) ||
        speed_x100 < 50U || speed_x100 > 200U ||
        (extras == NULL && extra_count != 0U) ||
        extra_count > YKV_LLM_TEST_MAX_EXTRAS) return 0U;
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return 0U;
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddStringToObject(root, "voice", voice);
    cJSON_AddStringToObject(root, "input", text);
    cJSON_AddStringToObject(root, "response_format", "wav");
    cJSON_AddNumberToObject(root, "speed", (double)speed_x100 / 100.0);
    for (size_t i = 0U; i < extra_count; ++i) {
        if (!extra_add(root, &extras[i])) {
            cJSON_Delete(root);
            return 0U;
        }
    }
    const bool ok = cJSON_PrintPreallocated(root, output, (int)capacity, false);
    cJSON_Delete(root);
    return ok ? strlen(output) : 0U;
}

static size_t part(void *output, size_t capacity, const char *prefix,
                   const void *data, size_t length)
{
    const size_t n = strlen(prefix);
    if (output == NULL || n > capacity || length > capacity - n) return 0U;
    memcpy(output, prefix, n);
    if (data != NULL) memcpy((char *)output + n, data, length);
    return n + length;
}

size_t ykv_json_stt_part_count(size_t extra_count)
{
    if (extra_count > YKV_LLM_TEST_MAX_EXTRAS) return 0U;
    return YKV_STT_MULTIPART_PARTS + extra_count;
}

size_t ykv_json_append_stt_part_ex(void *output, size_t capacity, size_t index,
                                   const void *wav, size_t wav_length,
                                   const char *model, const char *language,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count)
{
    if (model == NULL || language == NULL ||
        (extras == NULL && extra_count != 0U) ||
        extra_count > YKV_LLM_TEST_MAX_EXTRAS) return 0U;
    const size_t parts = YKV_STT_MULTIPART_PARTS + extra_count;
    if (index >= parts) return 0U;
    char text[768];
    if (index == 0U) {
        const int n = snprintf(text, sizeof(text),
                               "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s",
                               ykv_stt_multipart_boundary, model);
        return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
    }
    if (index == 1U) {
        const int n = snprintf(text, sizeof(text),
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\n%s"
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson"
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"temperature\"\r\n\r\n0",
                               ykv_stt_multipart_boundary, language,
                               ykv_stt_multipart_boundary, ykv_stt_multipart_boundary);
        return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
    }
    if (index < 2U + extra_count) {
        const ykv_llm_test_extra_t *extra = &extras[index - 2U];
        const int n = snprintf(text, sizeof(text),
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s",
                               ykv_stt_multipart_boundary, extra->name, extra->value);
        return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
    }
    if (index == 2U + extra_count) {
        const int n = snprintf(text, sizeof(text),
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"turn.wav\"\r\n"
                               "Content-Type: audio/wav\r\n\r\n", ykv_stt_multipart_boundary);
        return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
    }
    if (index == 3U + extra_count) {
        return part(output, capacity, "", wav, wav_length);
    }
    const int n = snprintf(text, sizeof(text), "\r\n--%s--\r\n", ykv_stt_multipart_boundary);
    return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
}

size_t ykv_json_append_stt_part(void *output, size_t capacity, size_t index,
                                const void *wav, size_t wav_length,
                                const char *model, const char *language)
{
    return ykv_json_append_stt_part_ex(output, capacity, index, wav, wav_length,
                                       model, language, NULL, 0U);
}

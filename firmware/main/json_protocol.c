#include "app_config.h"
#include "json_protocol.h"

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

size_t ykv_json_write_llm_request(const char *model, const char *transcript,
                                  char *output, size_t capacity)
{
    if (model == NULL || output == NULL || capacity == 0U ||
        !valid_utf8(transcript, 1330U)) return 0U;
    cJSON *root = cJSON_CreateObject();
    cJSON *messages = cJSON_CreateArray();
    cJSON *message = cJSON_CreateObject();
    if (root == NULL || messages == NULL || message == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(messages);
        cJSON_Delete(message);
        return 0U;
    }
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddStringToObject(message, "role", "user");
    cJSON_AddStringToObject(message, "content", transcript);
    cJSON_AddItemToArray(messages, message);
    cJSON_AddItemToObject(root, "messages", messages);
    cJSON_AddFalseToObject(root, "stream");
    const bool ok = cJSON_PrintPreallocated(root, output, (int)capacity, false);
    cJSON_Delete(root);
    return ok && strlen(output) <= 7680U ? strlen(output) : 0U;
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
    const bool ok = cJSON_IsString(text) && text->valuestring != NULL &&
                    strlen(text->valuestring) < capacity &&
                    valid_utf8(text->valuestring, 1330U);
    if (ok) {
        const size_t length_text = strlen(text->valuestring);
        memcpy(output, text->valuestring, length_text + 1U);
    } else {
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

size_t ykv_json_write_tts_request(const char *model, const char *voice,
                                  const char *text, unsigned speed_x100,
                                  unsigned max_chars, char *output, size_t capacity)
{
    if (model == NULL || voice == NULL || output == NULL || max_chars == 0U ||
        max_chars > APP_CONFIG_TEXT_MAX || !valid_utf8(text, max_chars) ||
        speed_x100 < 50U || speed_x100 > 200U) return 0U;
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return 0U;
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddStringToObject(root, "voice", voice);
    cJSON_AddStringToObject(root, "input", text);
    cJSON_AddStringToObject(root, "response_format", "wav");
    cJSON_AddNumberToObject(root, "speed", (double)speed_x100 / 100.0);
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

size_t ykv_json_append_stt_part(void *output, size_t capacity, size_t index,
                                const void *wav, size_t wav_length,
                                const char *model, const char *language)
{
    if (model == NULL || language == NULL || index >= YKV_STT_MULTIPART_PARTS) return 0U;
    char text[1024];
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
    if (index == 2U) {
        const int n = snprintf(text, sizeof(text),
                               "\r\n--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"turn.wav\"\r\n"
                               "Content-Type: audio/wav\r\n\r\n", ykv_stt_multipart_boundary);
        return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
    }
    if (index == 3U) {
        return part(output, capacity, "", wav, wav_length);
    }
    const int n = snprintf(text, sizeof(text), "\r\n--%s--\r\n", ykv_stt_multipart_boundary);
    return n < 0 || (size_t)n >= sizeof(text) ? 0U : part(output, capacity, text, NULL, 0U);
}

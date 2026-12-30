#include "app_config.h"
#include "json_protocol.h"

#include <limits.h>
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
    size_t scalars = 0U;
    bool meaningful = false;
    while (remaining != 0U) {
        unsigned codepoint;
        const unsigned size = utf8_scalar(p, remaining, &codepoint);
        if (size == 0U) return false;
        ++scalars;
        if (max_scalars != 0U && scalars > max_scalars) return false;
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

static bool transcript_space(unsigned cp)
{
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' ||
           cp == 0x00a0U || cp == 0x1680U ||
           (cp >= 0x2000U && cp <= 0x200aU) ||
           cp == 0x2028U || cp == 0x2029U || cp == 0x202fU ||
           cp == 0x205fU || cp == 0x3000U;
}

static bool transcript_invisible(unsigned cp)
{
    return cp < 0x20U || cp == 0x7fU || (cp >= 0x80U && cp <= 0x9fU) ||
           cp == 0x00adU || cp == 0x061cU || cp == 0x180eU ||
           (cp >= 0x200bU && cp <= 0x200fU) ||
           (cp >= 0x202aU && cp <= 0x202eU) ||
           (cp >= 0x2060U && cp <= 0x2064U) ||
           (cp >= 0x2066U && cp <= 0x206fU) ||
           cp == 0xfeffU || (cp >= 0xfe00U && cp <= 0xfe0fU) ||
           (cp >= 0xfff9U && cp <= 0xfffbU) ||
           (cp >= 0xe0100U && cp <= 0xe01efU);
}

/* Generic transcript hygiene for panel display and LLM requests: strict UTF-8,
 * one line and no invisible formatting controls. Printable Unicode text,
 * punctuation, brackets, Markdown, symbols, emoji and currency are preserved;
 * model-specific speech shaping belongs in the LLM system prompt. Invalid
 * UTF-8 bytes and invisible controls are dropped, whitespace collapses to a
 * single space and both ends are trimmed. */
static bool transcript_safe(const char *input, char *output, size_t output_size)
{
    if (input == NULL || output == NULL || output_size < 2U) return false;
    output[0] = '\0';
    const unsigned char *text = (const unsigned char *)input;
    const size_t length = strlen(input);
    size_t index = 0U;
    size_t used = 0U;
    bool pending_space = false;
    while (index < length) {
        unsigned cp = 0U;
        const size_t size = utf8_scalar(text + index, length - index, &cp);
        if (size == 0U) {
            ++index;
            continue;
        }
        if (transcript_space(cp)) {
            if (used != 0U) pending_space = true;
            index += size;
            continue;
        }
        if (transcript_invisible(cp)) {
            index += size;
            continue;
        }
        if (pending_space) {
            if (used + 1U >= output_size) goto fail;
            output[used++] = ' ';
            pending_space = false;
        }
        if (size >= output_size - used) goto fail;
        memcpy(output + used, text + index, size);
        used += size;
        index += size;
    }
    output[used] = '\0';
    return used != 0U;
fail:
    output[0] = '\0';
    return false;
}

/* Allocation-free JSON writer for outgoing LLM/TTS request bodies. The old
 * cJSON tree + PrintUnformatted size pass duplicated the whole system prompt
 * and grew a print buffer up to 2x the JSON size, which is the dominant heap
 * peak when a long saved prompt is sent on the board's limited largest free
 * block. Counting and writing are now a single deterministic pass. */
#define REQUEST_STREAM_BUFFER 256U
typedef struct {
    char *output;
    size_t capacity;
    size_t used;
    bool ok;
    ykv_json_sink_fn sink;
    void *sink_ctx;
    uint8_t buffer[REQUEST_STREAM_BUFFER];
    size_t buffered;
} request_json_writer_t;

static void request_json_begin(request_json_writer_t *writer, char *output,
                               size_t capacity)
{
    writer->output = output;
    writer->capacity = capacity;
    writer->used = 0U;
    writer->ok = output == NULL || capacity != 0U;
    writer->sink = NULL;
    writer->sink_ctx = NULL;
    writer->buffered = 0U;
}

static bool request_json_flush(request_json_writer_t *writer)
{
    if (writer->sink == NULL || writer->buffered == 0U) return true;
    const bool ok = writer->sink(writer->buffer, writer->buffered,
                                 writer->sink_ctx);
    writer->buffered = 0U;
    return ok;
}

static void request_json_text_n(request_json_writer_t *writer, const char *text,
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
    } else if (writer->sink != NULL) {
        const uint8_t *source = (const uint8_t *)text;
        size_t left = length;
        while (left > 0U && writer->ok) {
            const size_t space = sizeof(writer->buffer) - writer->buffered;
            const size_t take = left < space ? left : space;
            if (take != 0U) {
                memcpy(writer->buffer + writer->buffered, source, take);
                writer->buffered += take;
                source += take;
                left -= take;
            }
            if (writer->buffered == sizeof(writer->buffer) &&
                !request_json_flush(writer)) {
                writer->ok = false;
                return;
            }
        }
    }
    writer->used += length;
}

static void request_json_text(request_json_writer_t *writer, const char *text)
{
    request_json_text_n(writer, text, strlen(text));
}

static void request_json_char(request_json_writer_t *writer, char c)
{
    request_json_text_n(writer, &c, 1U);
}

static void request_json_string(request_json_writer_t *writer, const char *text)
{
    static const char hex[] = "0123456789abcdef";
    const char *value = text != NULL ? text : "";
    request_json_char(writer, '"');
    for (const unsigned char *p = (const unsigned char *)value;
         *p != 0U && writer->ok; ++p) {
        const unsigned char c = *p;
        switch (c) {
        case '"': request_json_text(writer, "\\\""); break;
        case '\\': request_json_text(writer, "\\\\"); break;
        case '\b': request_json_text(writer, "\\b"); break;
        case '\f': request_json_text(writer, "\\f"); break;
        case '\n': request_json_text(writer, "\\n"); break;
        case '\r': request_json_text(writer, "\\r"); break;
        case '\t': request_json_text(writer, "\\t"); break;
        default:
            if (c < 0x20U) {
                char escape[6] = {'\\', 'u', '0', '0',
                                  hex[c >> 4], hex[c & 0x0fU]};
                request_json_text_n(writer, escape, sizeof(escape));
            } else {
                request_json_char(writer, (char)c);
            }
            break;
        }
    }
    request_json_char(writer, '"');
}

static void request_json_extra(request_json_writer_t *writer,
                               const ykv_llm_test_extra_t *extra)
{
    /* Match the former cJSON path: an unknown extra type made request
     * sizing/writing fail without producing a body. */
    if (!writer->ok || extra == NULL ||
        extra->type > YKV_LLM_TEST_EXTRA_JSON) {
        writer->ok = false;
        return;
    }
    request_json_char(writer, ',');
    request_json_string(writer, extra->name);
    request_json_char(writer, ':');
    if (extra->type == YKV_LLM_TEST_EXTRA_STRING) {
        request_json_string(writer, extra->value);
    } else {
        request_json_text(writer, extra->value);
    }
}

static bool llm_request_valid(const char *model, const char *system_prompt,
                              const char *transcript,
                              const ykv_llm_test_extra_t *extras,
                              size_t extra_count)
{
    if (model == NULL || model[0] == '\0' ||
        (extras == NULL && extra_count != 0U) ||
        extra_count > YKV_LLM_TEST_MAX_EXTRAS ||
        !valid_utf8(transcript, 0U)) return false;
    const bool has_system = system_prompt != NULL && system_prompt[0] != '\0';
    return !has_system || ykv_llm_test_system_prompt_valid(system_prompt);
}

static void write_llm_request_json(const char *model, const char *system_prompt,
                                   const char *transcript,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    const bool has_system = system_prompt != NULL && system_prompt[0] != '\0';
    request_json_text(writer, "{\"model\":");
    request_json_string(writer, model);
    request_json_text(writer, ",\"messages\":[");
    if (has_system) {
        request_json_text(writer, "{\"role\":\"system\",\"content\":");
        request_json_string(writer, system_prompt);
        request_json_text(writer, "},");
    }
    request_json_text(writer, "{\"role\":\"user\",\"content\":");
    request_json_string(writer, transcript);
    request_json_text(writer, "}],\"stream\":false");
    for (size_t i = 0U; i < extra_count && writer->ok; ++i) {
        request_json_extra(writer, &extras[i]);
    }
    request_json_char(writer, '}');
}

size_t ykv_json_llm_request_size(const char *model, const char *system_prompt,
                                 const char *transcript,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count)
{
    if (!llm_request_valid(model, system_prompt, transcript, extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    write_llm_request_json(model, system_prompt, transcript, extras, extra_count,
                           &writer);
    if (!writer.ok || writer.used == SIZE_MAX) return 0U;
    return writer.used + 1U;
}

size_t ykv_json_write_llm_request(const char *model, const char *system_prompt,
                                  const char *transcript,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity)
{
    if (output == NULL || capacity == 0U ||
        capacity > (size_t)INT_MAX - 1U ||
        !llm_request_valid(model, system_prompt, transcript, extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, output, capacity);
    write_llm_request_json(model, system_prompt, transcript, extras, extra_count,
                           &writer);
    if (!writer.ok) return 0U;
    output[writer.used] = '\0';
    return writer.used;
}

size_t ykv_json_stream_llm_request(const char *model,
                                   const char *system_prompt,
                                   const char *transcript,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || !llm_request_valid(model, system_prompt, transcript,
                                           extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_llm_request_json(model, system_prompt, transcript, extras, extra_count,
                           &writer);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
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
    /* The transcript is stored and shown as one generic JSON-safe line:
     * invalid UTF-8, controls and invisible format characters are removed
     * before the text can reach the panel or the LLM request. */
    const bool ok = cJSON_IsString(text) && text->valuestring != NULL &&
                    transcript_safe(text->valuestring, output, capacity);
    if (!ok) {
        output[0] = '\0';
    }
    cJSON_Delete(root);
    return ok;
}

bool ykv_json_extract_llm_answer(const char *input, size_t length,
                                 char *output, size_t capacity)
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
                       valid_utf8(content->valuestring, 0U);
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

bool ykv_json_llm_text_valid(const char *text)
{
    return text != NULL && valid_utf8(text, 0U);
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
                                     char *output, size_t capacity)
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
    if (used == 0U || !valid_utf8(output, 0U)) {
        output[0] = '\0';
        return false;
    }
    return true;
}

bool ykv_json_extract_llm_answer_auto(const char *input, size_t length,
                                      char *output, size_t capacity)
{
    if (input == NULL || output == NULL || capacity < 2U || length == 0U) return false;
    size_t start = 0U;
    while (start < length && (input[start] == ' ' || input[start] == '\t' ||
                              input[start] == '\r' || input[start] == '\n')) {
        ++start;
    }
    if (start >= length) return false;
    if (input[start] == '{') {
        return ykv_json_extract_llm_answer(input, length, output, capacity);
    }
    return ykv_json_extract_llm_sse_answer(input, length, output, capacity);
}

static bool tts_request_valid(const char *model, const char *voice,
                              const char *text, unsigned speed_x100,
                              const ykv_llm_test_extra_t *extras,
                              size_t extra_count)
{
    return model != NULL && voice != NULL &&
           speed_x100 >= 50U && speed_x100 <= 200U &&
           ((extras == NULL && extra_count == 0U) || extras != NULL) &&
           extra_count <= YKV_LLM_TEST_MAX_EXTRAS &&
           valid_utf8(text, 0U);
}

static void request_json_speed(request_json_writer_t *writer,
                               unsigned speed_x100)
{
    const unsigned whole = speed_x100 / 100U;
    const unsigned fraction = speed_x100 % 100U;
    char text[12];
    if (fraction == 0U) {
        (void)snprintf(text, sizeof(text), "%u", whole);
    } else if (fraction % 10U == 0U) {
        (void)snprintf(text, sizeof(text), "%u.%u", whole, fraction / 10U);
    } else {
        (void)snprintf(text, sizeof(text), "%u.%02u", whole, fraction);
    }
    request_json_text(writer, text);
}

static void write_tts_request_json(const char *model, const char *voice,
                                   const char *text, unsigned speed_x100,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    request_json_text(writer, "{\"model\":");
    request_json_string(writer, model);
    request_json_text(writer, ",\"voice\":");
    request_json_string(writer, voice);
    request_json_text(writer, ",\"input\":");
    request_json_string(writer, text);
    request_json_text(writer,
                      ",\"response_format\":\"pcm\",\"stream\":true,"
                      "\"sample_rate\":24000,\"speed\":");
    request_json_speed(writer, speed_x100);
    for (size_t i = 0U; i < extra_count && writer->ok; ++i) {
        request_json_extra(writer, &extras[i]);
    }
    request_json_char(writer, '}');
}

size_t ykv_json_tts_request_size(const char *model, const char *voice,
                                 const char *text, unsigned speed_x100,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count)
{
    if (!tts_request_valid(model, voice, text, speed_x100,
                           extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    write_tts_request_json(model, voice, text, speed_x100, extras, extra_count,
                           &writer);
    if (!writer.ok || writer.used == SIZE_MAX) return 0U;
    return writer.used + 1U;
}

size_t ykv_json_write_tts_request(const char *model, const char *voice,
                                  const char *text, unsigned speed_x100,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity)
{
    if (output == NULL || capacity == 0U ||
        capacity > (size_t)INT_MAX - 1U ||
        !tts_request_valid(model, voice, text, speed_x100,
                           extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, output, capacity);
    write_tts_request_json(model, voice, text, speed_x100, extras, extra_count,
                           &writer);
    if (!writer.ok) return 0U;
    output[writer.used] = '\0';
    return writer.used;
}

size_t ykv_json_stream_tts_request(const char *model, const char *voice,
                                   const char *text, unsigned speed_x100,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || !tts_request_valid(model, voice, text, speed_x100,
                                           extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_tts_request_json(model, voice, text, speed_x100, extras, extra_count,
                           &writer);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
}

size_t ykv_json_stt_part_count(size_t extra_count)
{
    if (extra_count > YKV_LLM_TEST_MAX_EXTRAS) return 0U;
    return YKV_STT_MULTIPART_PARTS + extra_count;
}

static bool put_text(void *output, size_t capacity, size_t *used,
                     const char *text)
{
    if (text == NULL) return false;
    const size_t n = strlen(text);
    if (*used > capacity || n > capacity - *used) return false;
    if (output != NULL && n != 0U) memcpy((char *)output + *used, text, n);
    *used += n;
    return true;
}

static bool put_form_header(void *output, size_t capacity, size_t *used,
                            const char *name)
{
    return put_text(output, capacity, used, "\r\n--") &&
           put_text(output, capacity, used, ykv_stt_multipart_boundary) &&
           put_text(output, capacity, used,
                    "\r\nContent-Disposition: form-data; name=\"") &&
           put_text(output, capacity, used, name) &&
           put_text(output, capacity, used, "\"\r\n\r\n");
}

static size_t stt_part_ex_impl(void *output, size_t capacity, size_t index,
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
    if (index == 3U + extra_count) {
        if (wav_length > capacity) return 0U;
        if (output != NULL && wav_length != 0U && wav != NULL) {
            memcpy(output, wav, wav_length);
        }
        return wav_length;
    }
    size_t used = 0U;
    bool ok = false;
    if (index == 0U) {
        ok = put_text(output, capacity, &used, "--") &&
             put_text(output, capacity, &used, ykv_stt_multipart_boundary) &&
             put_text(output, capacity, &used,
                      "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n") &&
             put_text(output, capacity, &used, model);
    } else if (index == 1U) {
        ok = put_form_header(output, capacity, &used, "language") &&
             put_text(output, capacity, &used, language) &&
             put_form_header(output, capacity, &used, "response_format") &&
             put_text(output, capacity, &used, "json") &&
             put_form_header(output, capacity, &used, "temperature") &&
             put_text(output, capacity, &used, "0");
    } else if (index < 2U + extra_count) {
        const ykv_llm_test_extra_t *extra = &extras[index - 2U];
        ok = put_form_header(output, capacity, &used, extra->name) &&
             put_text(output, capacity, &used, extra->value);
    } else if (index == 2U + extra_count) {
        ok = put_text(output, capacity, &used, "\r\n--") &&
             put_text(output, capacity, &used, ykv_stt_multipart_boundary) &&
             put_text(output, capacity, &used,
                      "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"turn.wav\"\r\n"
                      "Content-Type: audio/wav\r\n\r\n");
    } else {
        ok = put_text(output, capacity, &used, "\r\n--") &&
             put_text(output, capacity, &used, ykv_stt_multipart_boundary) &&
             put_text(output, capacity, &used, "--\r\n");
    }
    return ok ? used : 0U;
}

size_t ykv_json_stt_part_size_ex(size_t index,
                                 const char *model, const char *language,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count)
{
    return stt_part_ex_impl(NULL, SIZE_MAX, index, NULL, 0U, model, language,
                            extras, extra_count);
}

size_t ykv_json_append_stt_part_ex(void *output, size_t capacity, size_t index,
                                   const void *wav, size_t wav_length,
                                   const char *model, const char *language,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count)
{
    if (output == NULL) return 0U;
    return stt_part_ex_impl(output, capacity, index, wav, wav_length, model,
                            language, extras, extra_count);
}

size_t ykv_json_append_stt_part(void *output, size_t capacity, size_t index,
                                const void *wav, size_t wav_length,
                                const char *model, const char *language)
{
    return ykv_json_append_stt_part_ex(output, capacity, index, wav, wav_length,
                                       model, language, NULL, 0U);
}

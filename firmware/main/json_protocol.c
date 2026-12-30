#include "app_config.h"
#include "json_protocol.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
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

static void request_json_string_content(request_json_writer_t *writer,
                                        const char *text)
{
    static const char hex[] = "0123456789abcdef";
    const char *value = text != NULL ? text : "";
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
}

static void request_json_string(request_json_writer_t *writer, const char *text)
{
    request_json_char(writer, '"');
    request_json_string_content(writer, text);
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

static bool llm_request_head_valid(const char *model,
                                   const char *system_prompt)
{
    if (model == NULL || model[0] == '\0') return false;
    const bool has_system = system_prompt != NULL && system_prompt[0] != '\0';
    return !has_system || ykv_llm_test_system_prompt_valid(system_prompt);
}

static bool llm_request_tail_valid(const ykv_llm_test_extra_t *extras,
                                   size_t extra_count)
{
    if (extras == NULL && extra_count != 0U) return false;
    if (extra_count > YKV_LLM_TEST_MAX_EXTRAS) return false;
    for (size_t i = 0U; i < extra_count; ++i) {
        if (extras[i].type > YKV_LLM_TEST_EXTRA_JSON) return false;
    }
    return true;
}

static void write_llm_request_head(const char *model,
                                   const char *system_prompt,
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
    request_json_text(writer, "{\"role\":\"user\",\"content\":\"");
}

static void write_llm_request_tail(const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    request_json_text(writer, "\"}],\"stream\":true");
    for (size_t i = 0U; i < extra_count && writer->ok; ++i) {
        request_json_extra(writer, &extras[i]);
    }
    request_json_char(writer, '}');
}

static void write_llm_request_json(const char *model, const char *system_prompt,
                                   const char *transcript,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    write_llm_request_head(model, system_prompt, writer);
    request_json_string_content(writer, transcript);
    write_llm_request_tail(extras, extra_count, writer);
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

size_t ykv_json_stream_llm_head(const char *model,
                                const char *system_prompt,
                                ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || !llm_request_head_valid(model, system_prompt)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_llm_request_head(model, system_prompt, &writer);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
}

size_t ykv_json_stream_llm_text(const char *text,
                                ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || text == NULL) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    request_json_string_content(&writer, text);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
}

size_t ykv_json_stream_llm_tail(const ykv_llm_test_extra_t *extras,
                                size_t extra_count,
                                ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || !llm_request_tail_valid(extras, extra_count)) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_llm_request_tail(extras, extra_count, &writer);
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

static ykv_llm_sse_line_status_t feed_llm_sse_common(
    const char *line, size_t length, char *output, size_t capacity, size_t *used,
    ykv_text_delta_fn on_delta, void *ctx)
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
    bool aborted = false;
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
                            const size_t before = *used;
                            memcpy(output + *used, content->valuestring, add);
                            *used += add;
                            output[*used] = '\0';
                            if (on_delta != NULL &&
                                !on_delta(output + before, add, ctx)) {
                                aborted = true;
                            }
                        }
                    }
                }
            }
        } else if (count != 0) {
            ok = false;
        }
    }
    cJSON_Delete(root);
    if (aborted) return YKV_LLM_SSE_ABORT;
    return ok ? YKV_LLM_SSE_EVENT : YKV_LLM_SSE_INVALID;
}

ykv_llm_sse_line_status_t ykv_json_feed_llm_sse_line(
    const char *line, size_t length, char *output, size_t capacity, size_t *used)
{
    return feed_llm_sse_common(line, length, output, capacity, used, NULL, NULL);
}

ykv_llm_sse_line_status_t ykv_json_feed_llm_sse_delta_line(
    const char *line, size_t length, char *output, size_t capacity,
    size_t *used, ykv_text_delta_fn on_delta, void *ctx)
{
    return feed_llm_sse_common(line, length, output, capacity, used,
                               on_delta, ctx);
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



/* Append one STT delta. Text stays raw UTF-8; on_delta sees only the newly
 * appended bytes so the LLM request can be fed incrementally. */
static bool stt_append_delta(char *output, size_t capacity, size_t *used,
                             const char *delta, ykv_text_delta_fn on_delta,
                             void *ctx, bool *aborted)
{
    if (output == NULL || used == NULL || capacity < 2U || *used >= capacity ||
        delta == NULL) return false;
    /* Transcript hygiene runs on the accumulated stream when it ends; deltas
     * are raw fragments and may include whitespace/control characters that the
     * final one-line form trims or drops. They must still be valid UTF-8. */
    const size_t length = strlen(delta);
    if (length == 0U) return true;
    if (length >= capacity - *used) return false;
    const size_t before = *used;
    memcpy(output + *used, delta, length);
    *used += length;
    output[*used] = '\0';
    if (on_delta != NULL && *used > before) {
        if (!on_delta(output + before, *used - before, ctx)) {
            *aborted = true;
            return true; /* appended text is kept, stream reports ABORT */
        }
    }
    return true;
}

void ykv_json_trim_stream_trailing_space(char *output, size_t *used)
{
    if (output == NULL || used == NULL) return;
    while (*used != 0U && output[*used - 1U] == ' ') --*used;
    output[*used] = '\0';
}

ykv_llm_sse_line_status_t ykv_json_feed_stt_sse_line(
    const char *line, size_t length, char *output, size_t capacity,
    size_t *used, ykv_text_delta_fn on_delta, void *ctx)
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
        while (tail < limit && (*tail == ' ' || *tail == '\t' || *tail == '\r')) ++tail;
        if (tail != limit) ok = false;
    }
    if (root == NULL || !cJSON_IsObject(root) || !ok) {
        cJSON_Delete(root);
        return YKV_LLM_SSE_INVALID;
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    ykv_llm_sse_line_status_t status = YKV_LLM_SSE_EVENT;
    if (!cJSON_IsString(type) || type->valuestring == NULL) {
        status = YKV_LLM_SSE_INVALID;
    } else if (strcmp(type->valuestring, "transcript.text.delta") == 0) {
        const cJSON *delta = cJSON_GetObjectItemCaseSensitive(root, "delta");
        bool aborted = false;
        if (!cJSON_IsString(delta) || delta->valuestring == NULL ||
            !stt_append_delta(output, capacity, used, delta->valuestring,
                              on_delta, ctx, &aborted)) {
            status = YKV_LLM_SSE_INVALID;
        } else if (aborted) {
            status = YKV_LLM_SSE_ABORT;
        }
    } else if (strcmp(type->valuestring, "transcript.text.done") == 0) {
        const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
        if (text != NULL && !cJSON_IsNull(text) &&
            (!cJSON_IsString(text) || text->valuestring == NULL)) {
            status = YKV_LLM_SSE_INVALID;
        } else if (*used == 0U) {
            const char *value = cJSON_IsString(text) && text->valuestring != NULL
                ? text->valuestring : "";
            bool aborted = false;
            if (!stt_append_delta(output, capacity, used, value,
                                  on_delta, ctx, &aborted)) {
                status = YKV_LLM_SSE_INVALID;
            } else if (aborted) {
                status = YKV_LLM_SSE_ABORT;
            }
        }
    } else {
        status = YKV_LLM_SSE_INVALID;
    }
    cJSON_Delete(root);
    return status;
}

/* Apply the same transcript hygiene as the non-streaming JSON path to the
 * accumulated SSE text before it is published. Deltas may carry invisible
 * whitespace; the final text is strict one-line trimmed UTF-8. */
bool ykv_json_stt_finish_stream(char *output, size_t capacity, size_t *used)
{
    if (output == NULL || used == NULL || capacity < 2U ||
        *used >= capacity) return false;
    char *safe = (char *)malloc(capacity);
    if (safe == NULL) return false;
    const bool ok = transcript_safe(output, safe, capacity);
    if (ok) {
        const size_t length = strlen(safe);
        memcpy(output, safe, length + 1U);
        *used = length;
    } else {
        output[0] = '\0';
        *used = 0U;
    }
    memset(safe, 0, capacity);
    free(safe);
    return ok;
}

static bool base64_char(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '+' || c == '/';
}

static unsigned base64_val(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return (unsigned)(c - 'A');
    if (c >= 'a' && c <= 'z') return (unsigned)(c - 'a' + 26);
    if (c >= '0' && c <= '9') return (unsigned)(c - '0' + 52);
    return c == '+' ? 62U : 63U;
}

static bool base64_decode_buffer(const char *text, size_t length,
                                 ykv_bytes_sink_fn on_audio, void *ctx)
{
    if (text == NULL || on_audio == NULL || length % 4U != 0U) return false;
    uint8_t out[384];
    size_t used = 0U;
    for (size_t i = 0U; i < length; i += 4U) {
        const unsigned char c0 = (unsigned char)text[i];
        const unsigned char c1 = (unsigned char)text[i + 1U];
        const unsigned char c2 = (unsigned char)text[i + 2U];
        const unsigned char c3 = (unsigned char)text[i + 3U];
        const bool p2 = c2 == '=';
        const bool p3 = c3 == '=';
        if (!base64_char(c0) || !base64_char(c1)) return false;
        if (p2) {
            if (!p3 || i + 4U != length) return false;
        } else if (!base64_char(c2)) {
            return false;
        } else if (p3) {
            if (i + 4U != length) return false;
        } else if (!base64_char(c3)) {
            return false;
        }
        const unsigned v = (base64_val(c0) << 18) | (base64_val(c1) << 12) |
                           (p2 ? 0U : base64_val(c2) << 6) |
                           ((p2 || p3) ? 0U : base64_val(c3));
        out[used++] = (uint8_t)((v >> 16) & 0xffU);
        if (!p2) out[used++] = (uint8_t)((v >> 8) & 0xffU);
        if (!p2 && !p3) out[used++] = (uint8_t)(v & 0xffU);
        if (used >= sizeof(out) - 3U || i + 4U == length) {
            if (used != 0U && !on_audio(out, used, ctx)) return false;
            used = 0U;
        }
    }
    return true;
}

ykv_llm_sse_line_status_t ykv_json_feed_tts_sse_line(
    const char *line, size_t length, ykv_bytes_sink_fn on_audio, void *ctx)
{
    if (line == NULL) return YKV_LLM_SSE_INVALID;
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
        while (tail < limit && (*tail == ' ' || *tail == '\t' || *tail == '\r')) ++tail;
        if (tail != limit) ok = false;
    }
    if (root == NULL || !cJSON_IsObject(root) || !ok) {
        cJSON_Delete(root);
        return YKV_LLM_SSE_INVALID;
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    ykv_llm_sse_line_status_t status = YKV_LLM_SSE_EVENT;
    if (!cJSON_IsString(type) || type->valuestring == NULL) {
        status = YKV_LLM_SSE_INVALID;
    } else if (strcmp(type->valuestring, "speech.audio.delta") == 0) {
        const cJSON *audio = cJSON_GetObjectItemCaseSensitive(root, "audio");
        if (!cJSON_IsString(audio) || audio->valuestring == NULL ||
            !base64_decode_buffer(audio->valuestring,
                                  strlen(audio->valuestring), on_audio, ctx)) {
            status = YKV_LLM_SSE_INVALID;
        }
    } else if (strcmp(type->valuestring, "speech.audio.done") == 0) {
        status = YKV_LLM_SSE_DONE;
    } else {
        status = YKV_LLM_SSE_INVALID;
    }
    cJSON_Delete(root);
    return status;
}

/* Streaming TTS SSE byte parser: never retains a base64 audio line. It
 * accumulates only a bounded event prefix, recognizes the speech.audio.delta
 * "audio":" value and decodes base64 as it arrives. States: 0 line start,
 * 1 data JSON prefix, 2 expect ':' after "audio" key, 3 expect opening quote,
 * 4 base64 value, 5 after value, 6 ignore line. */
void ykv_json_tts_sse_init(ykv_json_tts_sse_t *parser)
{
    if (parser != NULL) memset(parser, 0, sizeof(*parser));
}

static void tts_sse_reset(ykv_json_tts_sse_t *p)
{
    p->mode = 0U;
    p->prefix_used = 0U;
    p->b64_used = 0U;
    p->pcm_used = 0U;
    p->saw_padding = false;
    p->value_started = false;
}

static bool tts_sse_emit_byte(ykv_json_tts_sse_t *p, uint8_t byte,
                              ykv_bytes_sink_fn on_audio, void *ctx)
{
    if (p->pcm_used == sizeof(p->pcm)) {
        if (on_audio == NULL || !on_audio(p->pcm, p->pcm_used, ctx)) return false;
        p->pcm_used = 0U;
    }
    p->pcm[p->pcm_used++] = byte;
    return true;
}

static bool tts_sse_emit_b64_quantum(ykv_json_tts_sse_t *p,
                                     ykv_bytes_sink_fn on_audio, void *ctx)
{
    const bool p2 = p->b64[2] == '=';
    const bool p3 = p->b64[3] == '=';
    if (p2 && !p3) return false; /* "==" padding is complete */
    if (!base64_char((unsigned char)p->b64[0]) ||
        !base64_char((unsigned char)p->b64[1])) return false;
    if (!p2 && !base64_char((unsigned char)p->b64[2])) return false;
    if (!p2 && !p3 && !base64_char((unsigned char)p->b64[3])) return false;
    const unsigned v = (base64_val((unsigned char)p->b64[0]) << 18) |
                       (base64_val((unsigned char)p->b64[1]) << 12) |
                       (p2 ? 0U : base64_val((unsigned char)p->b64[2]) << 6) |
                       ((p2 || p3) ? 0U : base64_val((unsigned char)p->b64[3]));
    if (!tts_sse_emit_byte(p, (uint8_t)((v >> 16) & 0xffU), on_audio, ctx)) return false;
    if (!p2 && !tts_sse_emit_byte(p, (uint8_t)((v >> 8) & 0xffU), on_audio, ctx)) return false;
    if (!p2 && !p3 && !tts_sse_emit_byte(p, (uint8_t)(v & 0xffU), on_audio, ctx)) return false;
    if (p2 || p3) p->saw_padding = true;
    return true;
}

static ykv_llm_sse_line_status_t tts_sse_finish_head(ykv_json_tts_sse_t *p)
{
    size_t n = p->prefix_used;
    if (n > 0U && p->prefix[n - 1U] == '\r') --n;
    p->prefix[n] = '\0';
    char *text = p->prefix;
    while (*text == ' ' || *text == '\t') ++text;
    ykv_llm_sse_line_status_t status = YKV_LLM_SSE_EVENT;
    if (strcmp(text, "[DONE]") == 0) {
        status = YKV_LLM_SSE_DONE;
    } else if (strstr(text, "speech.audio.done") != NULL) {
        status = YKV_LLM_SSE_DONE;
    } else if (strstr(text, "speech.audio.delta") != NULL) {
        status = YKV_LLM_SSE_EVENT; /* empty delta: no audio field */
    } else {
        status = YKV_LLM_SSE_INVALID;
    }
    return status;
}

ykv_llm_sse_line_status_t ykv_json_tts_sse_feed(
    ykv_json_tts_sse_t *parser, const char *data, size_t length,
    ykv_bytes_sink_fn on_audio, void *ctx)
{
    if (parser == NULL || (data == NULL && length != 0U))
        return YKV_LLM_SSE_INVALID;
    if (parser->finished) return YKV_LLM_SSE_DONE;
    for (size_t i = 0U; i < length; ++i) {
        const char c = data[i];
        if (c == '\n') {
            if (parser->mode == 1U) {
                if (parser->b64_used != 0U || parser->value_started) {
                    return YKV_LLM_SSE_INVALID;
                }
                const ykv_llm_sse_line_status_t status = tts_sse_finish_head(parser);
                tts_sse_reset(parser);
                if (status == YKV_LLM_SSE_DONE) parser->finished = true;
                if (status != YKV_LLM_SSE_EVENT) return status;
                continue;
            }
            if (parser->mode == 4U || parser->mode == 2U || parser->mode == 3U) {
                return YKV_LLM_SSE_INVALID;
            }
            if (parser->mode == 5U && parser->pcm_used != 0U) {
                if (on_audio == NULL ||
                    !on_audio(parser->pcm, parser->pcm_used, ctx)) {
                    return YKV_LLM_SSE_INVALID;
                }
                parser->pcm_used = 0U;
            }
            tts_sse_reset(parser);
            continue;
        }
        if (parser->mode == 0U) {
            if (parser->prefix_used < 5U) parser->prefix[parser->prefix_used++] = c;
            if (parser->prefix_used == 5U) {
                if (memcmp(parser->prefix, "data:", 5U) == 0) {
                    parser->prefix_used = 0U;
                    parser->mode = 1U;
                } else {
                    parser->prefix_used = 0U;
                    parser->mode = 6U;
                }
            }
            continue;
        }
        if (parser->mode == 6U) continue;
        if (parser->mode == 1U) {
            if (parser->prefix_used >= sizeof(parser->prefix) - 1U)
                return YKV_LLM_SSE_INVALID;
            parser->prefix[parser->prefix_used++] = c;
            const size_t h = parser->prefix_used;
            if (c == '"' && h >= 7U &&
                memcmp(parser->prefix + h - 7U, "\"audio\"", 7U) == 0) {
                parser->mode = 2U;
                parser->prefix_used = 0U;
            }
            continue;
        }
        if (parser->mode == 2U) {
            if (c == ' ' || c == '\t' || c == '\r') continue;
            if (c != ':') return YKV_LLM_SSE_INVALID;
            parser->mode = 3U;
            continue;
        }
        if (parser->mode == 3U) {
            if (c == ' ' || c == '\t' || c == '\r') continue;
            if (c != '"') return YKV_LLM_SSE_INVALID;
            parser->mode = 4U;
            parser->b64_used = 0U;
            parser->pcm_used = 0U;
            parser->saw_padding = false;
            continue;
        }
        if (parser->mode == 4U) {
            if (c == '"') {
                if (parser->b64_used != 0U) return YKV_LLM_SSE_INVALID;
                if (parser->pcm_used != 0U) {
                    if (on_audio == NULL ||
                        !on_audio(parser->pcm, parser->pcm_used, ctx)) {
                        return YKV_LLM_SSE_INVALID;
                    }
                    parser->pcm_used = 0U;
                }
                parser->mode = 5U;
                continue;
            }
            if (c == '\r') continue;
            if (parser->saw_padding) return YKV_LLM_SSE_INVALID;
            if (!base64_char((unsigned char)c) && c != '=')
                return YKV_LLM_SSE_INVALID;
            parser->b64[parser->b64_used++] = c;
            if (parser->b64_used == 4U) {
                if (!tts_sse_emit_b64_quantum(parser, on_audio, ctx))
                    return YKV_LLM_SSE_INVALID;
                parser->b64_used = 0U;
            }
            continue;
        }
        if (parser->mode == 5U) continue;
    }
    /* At a chunk boundary inside the audio value, forward the decoded batch so
     * playback starts while the base64 line is still arriving. */
    if (parser->mode == 4U && parser->pcm_used != 0U) {
        if (on_audio == NULL ||
            !on_audio(parser->pcm, parser->pcm_used, ctx)) {
            return YKV_LLM_SSE_INVALID;
        }
        parser->pcm_used = 0U;
    }
    return YKV_LLM_SSE_EVENT;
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

static void write_tts_request_head(const char *model, const char *voice,
                                   request_json_writer_t *writer)
{
    request_json_text(writer, "{\"model\":");
    request_json_string(writer, model);
    request_json_text(writer, ",\"voice\":");
    request_json_string(writer, voice);
    request_json_text(writer, ",\"input\":\"");
}

static void write_tts_request_tail(unsigned speed_x100,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    request_json_text(writer,
                      "\",\"response_format\":\"pcm\",\"stream\":true,"
                      "\"sample_rate\":24000,\"speed\":");
    request_json_speed(writer, speed_x100);
    request_json_text(writer, ",\"stream_format\":\"sse\"");
    for (size_t i = 0U; i < extra_count && writer->ok; ++i) {
        request_json_extra(writer, &extras[i]);
    }
    request_json_char(writer, '}');
}

static void write_tts_request_json(const char *model, const char *voice,
                                   const char *text, unsigned speed_x100,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   request_json_writer_t *writer)
{
    write_tts_request_head(model, voice, writer);
    request_json_string_content(writer, text);
    write_tts_request_tail(speed_x100, extras, extra_count, writer);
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

size_t ykv_json_stream_tts_head(const char *model, const char *voice,
                                ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || model == NULL || voice == NULL) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_tts_request_head(model, voice, &writer);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
}

size_t ykv_json_stream_tts_text(const char *text, ykv_json_sink_fn sink,
                                void *ctx)
{
    if (sink == NULL || text == NULL) return 0U;
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    request_json_string_content(&writer, text);
    if (writer.ok && !request_json_flush(&writer)) writer.ok = false;
    return writer.ok ? writer.used : 0U;
}

size_t ykv_json_stream_tts_tail(const ykv_llm_test_extra_t *extras,
                                size_t extra_count, unsigned speed_x100,
                                ykv_json_sink_fn sink, void *ctx)
{
    if (sink == NULL || speed_x100 < 50U || speed_x100 > 200U ||
        (extras == NULL && extra_count != 0U) ||
        extra_count > YKV_LLM_TEST_MAX_EXTRAS) return 0U;
    for (size_t i = 0U; i < extra_count; ++i) {
        if (extras[i].type > YKV_LLM_TEST_EXTRA_JSON) return 0U;
    }
    request_json_writer_t writer;
    request_json_begin(&writer, NULL, 0U);
    writer.sink = sink;
    writer.sink_ctx = ctx;
    write_tts_request_tail(speed_x100, extras, extra_count, &writer);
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
             put_text(output, capacity, &used, "0") &&
             put_form_header(output, capacity, &used, "stream") &&
             put_text(output, capacity, &used, "true");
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

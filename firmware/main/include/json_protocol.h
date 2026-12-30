#ifndef YANKIVO_JSON_PROTOCOL_H
#define YANKIVO_JSON_PROTOCOL_H

#include "llm_test_config.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* JSON-only testable protocol helpers. Returned text has no request history and
 * is never a log source. Failure never publishes a partial answer. */
/* Request envelope: model + optional leading system message (NULL or empty
 * sends none) + exactly one current user message + stream:true, plus the
 * panel's extra request-body fields (may be NULL/0). Return 0 on invalid
 * input/bound. Output remains NUL-terminated on success but JSON/WAV byte
 * lengths include no trailing NUL. */
/* Required buffer size including the trailing NUL, or 0 for invalid input. */
size_t ykv_json_llm_request_size(const char *model, const char *system_prompt,
                                 const char *transcript,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count);
size_t ykv_json_write_llm_request(const char *model, const char *system_prompt,
                                  const char *transcript,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity);
/* Streaming request writer: emits the exact same bytes as
 * ykv_json_write_llm_request (without the trailing NUL) to sink() in bounded
 * pieces and returns the byte count, or 0 on invalid input/sink failure. */
typedef bool (*ykv_json_sink_fn)(const void *data, size_t length, void *ctx);
size_t ykv_json_stream_llm_request(const char *model,
                                   const char *system_prompt,
                                   const char *transcript,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   ykv_json_sink_fn sink, void *ctx);
/* Incremental stream:true request pieces. Concatenation equals the whole
 * request writer for the final text. */
size_t ykv_json_stream_llm_head(const char *model,
                                const char *system_prompt,
                                ykv_json_sink_fn sink, void *ctx);
size_t ykv_json_stream_llm_text(const char *text,
                                ykv_json_sink_fn sink, void *ctx);
size_t ykv_json_stream_llm_tail(const ykv_llm_test_extra_t *extras,
                                size_t extra_count,
                                ykv_json_sink_fn sink, void *ctx);
bool ykv_json_extract_stt_text(const char *input, size_t length,
                               char *output, size_t capacity);
bool ykv_json_extract_llm_answer(const char *input, size_t length,
                                 char *output, size_t capacity);
/* OpenAI-compatible SSE (`data: {...}` / `data: [DONE]`) extraction:
 * concatenates choices[0].delta.content strings. */
bool ykv_json_extract_llm_sse_answer(const char *input, size_t length,
                                     char *output, size_t capacity);
typedef enum {
    YKV_LLM_SSE_INVALID = 0,
    YKV_LLM_SSE_IGNORE,
    YKV_LLM_SSE_EVENT,
    YKV_LLM_SSE_DONE,
    YKV_LLM_SSE_ABORT
} ykv_llm_sse_line_status_t;
#ifndef YKV_TEXT_DELTA_FN_DEFINED
#define YKV_TEXT_DELTA_FN_DEFINED
typedef bool (*ykv_text_delta_fn)(const char *text, size_t length, void *ctx);
#endif
typedef bool (*ykv_bytes_sink_fn)(const uint8_t *data, size_t length, void *ctx);
/* Incremental SSE line feed for bounded streaming reads; line excludes CR/LF.
 * output must start as "" with *used == 0. */
ykv_llm_sse_line_status_t ykv_json_feed_llm_sse_line(
    const char *line, size_t length, char *output, size_t capacity, size_t *used);
/* Callback variant: content fragments are appended to output and passed to
 * on_delta; false from on_delta returns YKV_LLM_SSE_ABORT. */
ykv_llm_sse_line_status_t ykv_json_feed_llm_sse_delta_line(
    const char *line, size_t length, char *output, size_t capacity,
    size_t *used, ykv_text_delta_fn on_delta, void *ctx);
/* Incremental STT SSE (`transcript.text.delta` / `transcript.text.done` /
 * `[DONE]`); on_delta receives each appended fragment. */
void ykv_json_trim_stream_trailing_space(char *output, size_t *used);
/* Applies the non-streaming transcript hygiene (strict UTF-8, one line,
 * trimmed, invisible controls removed) to the accumulated SSE transcript. */
bool ykv_json_stt_finish_stream(char *output, size_t capacity, size_t *used);
ykv_llm_sse_line_status_t ykv_json_feed_stt_sse_line(
    const char *line, size_t length, char *output, size_t capacity,
    size_t *used, ykv_text_delta_fn on_delta, void *ctx);
/* Incremental TTS SSE (`speech.audio.delta` base64 PCM; `speech.audio.done`). */
ykv_llm_sse_line_status_t ykv_json_feed_tts_sse_line(
    const char *line, size_t length, ykv_bytes_sink_fn on_audio, void *ctx);
/* Byte-streaming TTS SSE parser: bounded prefix only, base64 audio is decoded
 * as it arrives and never retained as a line. */
typedef struct {
    uint8_t mode;
    char prefix[1024];
    size_t prefix_used;
    char b64[4];
    size_t b64_used;
    uint8_t pcm[1020];
    size_t pcm_used;
    bool saw_padding;
    bool value_started;
    bool finished;
} ykv_json_tts_sse_t;
void ykv_json_tts_sse_init(ykv_json_tts_sse_t *parser);
ykv_llm_sse_line_status_t ykv_json_tts_sse_feed(
    ykv_json_tts_sse_t *parser, const char *data, size_t length,
    ykv_bytes_sink_fn on_audio, void *ctx);
bool ykv_json_llm_text_valid(const char *text);
/* Chooses JSON or SSE from the first non-whitespace byte. */
bool ykv_json_extract_llm_answer_auto(const char *input, size_t length,
                                      char *output, size_t capacity);
size_t ykv_json_tts_request_size(const char *model, const char *voice,
                                 const char *text, unsigned speed_x100,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count);
size_t ykv_json_write_tts_request(const char *model, const char *voice,
                                  const char *text, unsigned speed_x100,
                                  const ykv_llm_test_extra_t *extras,
                                  size_t extra_count,
                                  char *output, size_t capacity);
size_t ykv_json_stream_tts_request(const char *model, const char *voice,
                                   const char *text, unsigned speed_x100,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count,
                                   ykv_json_sink_fn sink, void *ctx);
/* Incremental stream:true SSE TTS request pieces (stream_format:"sse"). */
size_t ykv_json_stream_tts_head(const char *model, const char *voice,
                                ykv_json_sink_fn sink, void *ctx);
size_t ykv_json_stream_tts_text(const char *text, ykv_json_sink_fn sink,
                                void *ctx);
size_t ykv_json_stream_tts_tail(const ykv_llm_test_extra_t *extras,
                                size_t extra_count, unsigned speed_x100,
                                ykv_json_sink_fn sink, void *ctx);
size_t ykv_json_append_stt_part(void *output, size_t capacity, size_t index,
                                const void *wav, size_t wav_length,
                                const char *model, const char *language);
/* Same multipart writer with extra text form fields inserted before the file
 * part. Valid indices are 0 .. (4 + extra_count); see the implementation. */
size_t ykv_json_stt_part_size_ex(size_t index,
                                 const char *model, const char *language,
                                 const ykv_llm_test_extra_t *extras,
                                 size_t extra_count);
size_t ykv_json_append_stt_part_ex(void *output, size_t capacity, size_t index,
                                   const void *wav, size_t wav_length,
                                   const char *model, const char *language,
                                   const ykv_llm_test_extra_t *extras,
                                   size_t extra_count);
size_t ykv_json_stt_part_count(size_t extra_count);

#define YKV_STT_MULTIPART_PARTS 5U
extern const char ykv_stt_multipart_boundary[];

#endif

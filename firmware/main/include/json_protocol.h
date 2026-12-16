#ifndef YANKIVO_JSON_PROTOCOL_H
#define YANKIVO_JSON_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>

/* JSON-only testable protocol helpers. Returned text has no request history and
 * is never a log source. Failure never publishes a partial answer. */
/* Frozen request envelope: model + exactly one current user message +
 * stream:false. Return 0 on invalid input/bound. Output remains NUL-terminated
 * on success but JSON/WAV byte lengths include no trailing NUL. */
size_t ykv_json_write_llm_request(const char *model, const char *transcript,
                                  char *output, size_t capacity);
bool ykv_json_extract_stt_text(const char *input, size_t length,
                               char *output, size_t capacity);
bool ykv_json_extract_llm_answer(const char *input, size_t length,
                                 char *output, size_t capacity,
                                 unsigned max_unicode_scalars);
size_t ykv_json_write_tts_request(const char *model, const char *voice,
                                  const char *text, unsigned speed_x100,
                                  unsigned max_chars, char *output, size_t capacity);
size_t ykv_json_append_stt_part(void *output, size_t capacity, size_t index,
                                const void *wav, size_t wav_length,
                                const char *model, const char *language);

#define YKV_STT_MULTIPART_PARTS 5U
extern const char ykv_stt_multipart_boundary[];

#endif

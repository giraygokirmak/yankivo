#ifndef YANKIVO_TEXT_SPEECH_H
#define YANKIVO_TEXT_SPEECH_H

#include <stdbool.h>
#include <stddef.h>

/* Text preparation shared by the STT panel, the LLM request and the TTS
 * request.
 *
 * The character policy follows the VoxCPM2 documentation: only punctuation is
 * a prosody cue (period/question mark close a sentence, comma is a short pause,
 * ellipsis adds hesitation), a parenthesized prefix is a voice/style
 * instruction and braces select phoneme input, and numbers are expanded by the
 * model only when normalize=True.
 *
 * - ykv_text_json_safe() produces one readable line and applies the same
 *   character policy: invalid UTF-8 bytes, C0/C1 control characters, invisible
 *   format characters (zero width, bidi, BOM, tag/variation selectors), the
 *   VoxCPM2 control delimiters ( ) [ ] { } < >, Markdown markers, decorative
 *   symbols, arrows, box drawing, pictographs, emoji and currency signs are
 *   removed. White space collapses to single spaces and both ends are trimmed,
 *   so the result can be embedded in a JSON string, shown in the panel or
 *   logged.
 * - ykv_text_spoken() additionally removes Markdown structure that is not
 *   spoken (headings, bullets, quotes, inline code, link targets, HTML tags),
 *   turns dashes and ellipses into the documented comma pause, and writes
 *   numbers as Turkish words, including thousands separators, decimals and
 *   percentages.
 *
 * Both write a NUL-terminated string, never read past the input NUL and return
 * false when the output bound is exceeded or nothing printable remains. */
#define YKV_TEXT_SPOKEN_MAX 6144U

bool ykv_text_json_safe(const char *input, char *output, size_t output_size);
bool ykv_text_spoken(const char *input, char *output, size_t output_size);

#endif

#include "text_speech.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Bounded writer: every append keeps the output NUL-terminated so a failed
 * conversion never publishes a partial string. */
typedef struct {
    char *out;
    size_t size;
    size_t used;
    bool ok;
} writer_t;

static bool put_bytes(writer_t *writer, const char *data, size_t length)
{
    if (!writer->ok) return false;
    if (length >= writer->size - writer->used) {
        writer->ok = false;
        return false;
    }
    memcpy(writer->out + writer->used, data, length);
    writer->used += length;
    writer->out[writer->used] = '\0';
    return true;
}

static bool put_space(writer_t *writer)
{
    if (!writer->ok || writer->used == 0U) return writer->ok;
    if (writer->out[writer->used - 1U] == ' ') return true;
    return put_bytes(writer, " ", 1U);
}

static bool put_comma(writer_t *writer)
{
    if (!writer->ok) return false;
    if (writer->used > 0U && writer->out[writer->used - 1U] == ' ') {
        writer->out[writer->used - 1U] = ',';
        return true;
    }
    return put_bytes(writer, ",", 1U);
}

static bool put_word(writer_t *writer, const char *word)
{
    if (!writer->ok) return false;
    if (writer->used != 0U && writer->out[writer->used - 1U] != ' ') {
        (void)put_space(writer);
    }
    return put_bytes(writer, word, strlen(word));
}

/* UTF-8 decoding with the same strict rules as the JSON protocol: overlong
 * forms, surrogates and scalars above U+10FFFF are invalid. A return value of
 * 0 marks a byte that must be dropped. */
static size_t utf8_decode(const unsigned char *text, size_t remaining,
                          unsigned *codepoint)
{
    if (remaining == 0U) return 0U;
    const unsigned char first = text[0];
    if (first < 0x80U) {
        *codepoint = first;
        return 1U;
    }
    size_t size;
    unsigned value;
    unsigned minimum;
    if (first >= 0xc2U && first <= 0xdfU) {
        size = 2U;
        value = first & 0x1fU;
        minimum = 0x80U;
    } else if (first >= 0xe0U && first <= 0xefU) {
        size = 3U;
        value = first & 0x0fU;
        minimum = 0x800U;
    } else if (first >= 0xf0U && first <= 0xf4U) {
        size = 4U;
        value = first & 0x07U;
        minimum = 0x10000U;
    } else {
        return 0U;
    }
    if (remaining < size) return 0U;
    for (size_t i = 1U; i < size; ++i) {
        if ((text[i] & 0xc0U) != 0x80U) return 0U;
        value = (value << 6) | (text[i] & 0x3fU);
    }
    if (value < minimum || value > 0x10ffffU ||
        (value >= 0xd800U && value <= 0xdfffU)) {
        return 0U;
    }
    *codepoint = value;
    return size;
}

static bool is_space(unsigned cp)
{
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' ||
           cp == 0x00a0U || cp == 0x1680U || (cp >= 0x2000U && cp <= 0x200aU) ||
           cp == 0x2028U || cp == 0x2029U || cp == 0x202fU || cp == 0x205fU ||
           cp == 0x3000U;
}

/* Character policy. It follows what VoxCPM2 documents about its text input:
 *
 * - Only punctuation is a prosody cue: a period or question mark closes a
 *   sentence, a comma is a short pause, an ellipsis adds hesitation. Symbols
 *   outside that set have no spoken form and must not reach the model.
 * - A parenthesized group in front of the text is a voice/style instruction and
 *   text in curly braces selects phoneme input. Forwarding either by accident
 *   removes real words from the audio ("(genç kadın)Merhaba" would lose the
 *   instruction instead of speaking it), so the delimiters are dropped and only
 *   the words remain.
 * - Numbers, dates and percentages are expanded by the model only when
 *   normalize=True; this firmware writes Turkish words itself instead.
 *
 * The same policy is applied to the STT transcript (JSON-safe form) and to the
 * text sent to TTS: neither carries control syntax, invisible format characters
 * or pictographs. */
typedef enum {
    SCALAR_KEEP,  /* printable prose */
    SCALAR_SPACE, /* removed, but keeps the neighbouring words apart */
    SCALAR_DROP,  /* removed without leaving a boundary */
} scalar_action_t;

static scalar_action_t classify_scalar(unsigned cp)
{
    /* C0/C1 controls, DEL and soft hyphen. */
    if (cp < 0x20U || cp == 0x7fU || (cp >= 0x80U && cp <= 0x9fU) ||
        cp == 0x00adU) {
        return SCALAR_DROP;
    }
    /* Invisible formatting: zero width marks, bidi controls, BOM, interlinear
     * annotation, variation selectors and tag characters. */
    if (cp == 0x061cU || cp == 0x180eU ||
        (cp >= 0x200bU && cp <= 0x200fU) || (cp >= 0x202aU && cp <= 0x202eU) ||
        (cp >= 0x2060U && cp <= 0x2064U) || (cp >= 0x2066U && cp <= 0x206fU) ||
        cp == 0xfeffU || (cp >= 0xfe00U && cp <= 0xfe0fU) ||
        (cp >= 0xfff9U && cp <= 0xfffbU) || (cp >= 0xe0100U && cp <= 0xe01efU)) {
        return SCALAR_DROP;
    }
    /* VoxCPM2 control syntax and decorative brackets. */
    if (cp == '(' || cp == ')' || cp == '[' || cp == ']' || cp == '{' ||
        cp == '}' || cp == '<' || cp == '>' || cp == 0xff08U || cp == 0xff09U ||
        cp == 0xff3bU || cp == 0xff3dU || cp == 0xff5bU || cp == 0xff5dU ||
        (cp >= 0x3008U && cp <= 0x3011U) || cp == 0x3014U || cp == 0x3015U) {
        return SCALAR_SPACE;
    }
    /* Markdown emphasis/code/table markers, math and path separators. */
    if (cp == '*' || cp == '`' || cp == '~' || cp == '|' || cp == '^' ||
        cp == '\\' || cp == '_' || cp == '+' || cp == '=' || cp == '#' ||
        cp == '@' || cp == '$' || cp == '/') {
        return SCALAR_SPACE;
    }
    /* Decorative marks that are never read aloud. */
    if (cp == 0x00a7U || cp == 0x00a8U || cp == 0x00aaU || cp == 0x00acU ||
        cp == 0x00afU || cp == 0x00b0U || cp == 0x00b1U || cp == 0x00b4U ||
        cp == 0x00b8U || cp == 0x00a9U || cp == 0x00aeU || cp == 0x2122U) {
        return SCALAR_DROP;
    }
    /* Bullet/middle-dot separators become a word boundary. */
    if (cp == 0x00b7U || cp == 0x2022U || cp == 0x2023U || cp == 0x2043U ||
        cp == 0x2219U) {
        return SCALAR_SPACE;
    }
    /* Currency signs. */
    if ((cp >= 0x20a0U && cp <= 0x20bfU) || cp == 0x00a2U || cp == 0x00a3U ||
        cp == 0x00a5U) {
        return SCALAR_SPACE;
    }
    /* Arrows, mathematical and technical symbols. */
    if (cp >= 0x2190U && cp <= 0x23ffU) return SCALAR_SPACE;
    /* Box drawing, block elements, geometric shapes, dingbats, musical notes
     * and miscellaneous symbols (emoji live just above this block). */
    if (cp >= 0x2500U && cp <= 0x27bfU) return SCALAR_SPACE;
    if (cp >= 0x2b00U && cp <= 0x2bffU) return SCALAR_SPACE;
    /* Emoji, pictographs, flags and their regional indicators. */
    if (cp >= 0x1f000U && cp <= 0x1faffU) return SCALAR_SPACE;
    return SCALAR_KEEP;
}

/* Punctuation that never starts a line: a space left by a removed delimiter is
 * folded into it, so "(not) ," becomes "not," instead of "not ,". */
static bool is_sentence_punctuation(unsigned cp)
{
    return cp == '.' || cp == ',' || cp == ';' || cp == ':' || cp == '!' ||
           cp == '?';
}

/* Applies the policy to one decoded scalar. It also folds the full-width
 * punctuation that sometimes arrives from Chinese-trained models into the ASCII
 * characters VoxCPM2 documents as prosody cues. */
static bool put_scalar(writer_t *writer, const unsigned char *bytes,
                       size_t size, unsigned cp)
{
    if (is_space(cp)) return put_space(writer);
    switch (cp) {
    case 0xff0cU: /* ， */
    case 0x3001U: /* 、 */
        return put_comma(writer);
    case 0x3002U: return put_bytes(writer, ".", 1U);
    case 0xff1fU: return put_bytes(writer, "?", 1U);
    case 0xff01U: return put_bytes(writer, "!", 1U);
    case 0xff1aU: return put_bytes(writer, ":", 1U);
    case 0xff1bU: return put_bytes(writer, ";", 1U);
    default: break;
    }
    switch (classify_scalar(cp)) {
    case SCALAR_SPACE: return put_space(writer);
    case SCALAR_DROP: return writer->ok;
    default:
        if (is_sentence_punctuation(cp) && writer->used != 0U &&
            writer->out[writer->used - 1U] == ' ') {
            writer->out[writer->used - 1U] = (char)cp;
            return true;
        }
        return put_bytes(writer, (const char *)bytes, size);
    }
}

static bool is_word_scalar(unsigned cp)
{
    return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 'A' && cp <= 'Z') || cp == '_' || cp >= 0x80U;
}

/* Characters that join parts of an identifier or a version. They keep the
 * token open so "v3", "gpt-4" and "whisper-v3" are not turned into words. */
static bool is_connector(unsigned cp)
{
    return cp == '.' || cp == '-' || cp == '/' || cp == '_' || cp == '@' ||
           cp == '#' || cp == ':' || cp == '\\';
}

static bool next_is_word_scalar(const unsigned char *text, size_t remaining)
{
    unsigned cp = 0U;
    return utf8_decode(text, remaining, &cp) != 0U && is_word_scalar(cp);
}

bool ykv_text_json_safe(const char *input, char *output, size_t output_size)
{
    if (input == NULL || output == NULL || output_size < 2U) return false;
    writer_t writer = {output, output_size, 0U, true};
    output[0] = '\0';
    const unsigned char *text = (const unsigned char *)input;
    const size_t length = strlen(input);
    size_t index = 0U;
    while (index < length) {
        unsigned cp = 0U;
        const size_t size = utf8_decode(text + index, length - index, &cp);
        if (size == 0U) {
            ++index;
            continue;
        }
        (void)put_scalar(&writer, text + index, size, cp);
        index += size;
    }
    if (writer.ok && writer.used != 0U &&
        writer.out[writer.used - 1U] == ' ') {
        --writer.used;
        writer.out[writer.used] = '\0';
    }
    return writer.ok && writer.used != 0U;
}

/* Turkish number words. Universal character names keep this source ASCII and
 * let the compiler emit UTF-8 regardless of the host code page. */
static const char *const digits_tr[10] = {
    "s\u0131f\u0131r", "bir", "iki", "\u00fc\u00e7", "d\u00f6rt",
    "be\u015f", "alt\u0131", "yedi", "sekiz", "dokuz",
};

static const char *const tens_tr[10] = {
    "", "on", "yirmi", "otuz", "k\u0131rk", "elli",
    "altm\u0131\u015f", "yetmi\u015f", "seksen", "doksan",
};

static bool put_digits_one_by_one(writer_t *writer, const char *digits,
                                  size_t length)
{
    for (size_t i = 0U; i < length; ++i) {
        (void)put_word(writer, digits_tr[(unsigned)(digits[i] - '0')]);
    }
    return writer->ok;
}

static bool put_below_thousand(writer_t *writer, unsigned value)
{
    if (value >= 100U) {
        const unsigned hundreds = value / 100U;
        if (hundreds > 1U) (void)put_word(writer, digits_tr[hundreds]);
        (void)put_word(writer, "y\u00fcz");
        value %= 100U;
    }
    if (value >= 10U) {
        (void)put_word(writer, tens_tr[value / 10U]);
        value %= 10U;
    }
    if (value != 0U) (void)put_word(writer, digits_tr[value]);
    return writer->ok;
}

static bool put_number(writer_t *writer, unsigned long long value)
{
    if (value == 0U) return put_word(writer, digits_tr[0]);
    if (value >= 1000000000ULL) {
        (void)put_below_thousand(writer, (unsigned)(value / 1000000000ULL));
        (void)put_word(writer, "milyar");
        value %= 1000000000ULL;
        if (value != 0U) (void)put_space(writer);
    }
    if (value >= 1000000ULL) {
        (void)put_below_thousand(writer, (unsigned)(value / 1000000ULL));
        (void)put_word(writer, "milyon");
        value %= 1000000ULL;
        if (value != 0U) (void)put_space(writer);
    }
    if (value >= 1000ULL) {
        const unsigned thousands = (unsigned)(value / 1000ULL);
        if (thousands > 1U) (void)put_below_thousand(writer, thousands);
        (void)put_word(writer, "bin");
        value %= 1000ULL;
        if (value != 0U) (void)put_space(writer);
    }
    if (value != 0U) (void)put_below_thousand(writer, (unsigned)value);
    return writer->ok;
}

#define NUMBER_GROUPS_MAX 6U
#define NUMBER_DIGITS_MAX 12U

typedef struct {
    unsigned long long value;
    size_t digits;
    char separator; /* separator that precedes this group */
} number_group_t;

/* Expands one ASCII number run. Separators are accepted only between digits.
 * Turkish conventions decide the meaning: '.' groups thousands, ',' starts a
 * decimal; a single '.' followed by one or two digits is read as a decimal,
 * anything else with mismatched groups is read group by group (dates). */
static bool expand_number(writer_t *writer, const unsigned char *text,
                          size_t remaining, size_t *consumed)
{
    number_group_t groups[NUMBER_GROUPS_MAX];
    size_t group_count = 0U;
    size_t index = 0U;
    size_t total_digits = 0U;
    while (index < remaining) {
        const unsigned char c = text[index];
        if (c >= '0' && c <= '9') {
            if (group_count == 0U) {
                groups[0].value = 0U;
                groups[0].digits = 0U;
                groups[0].separator = '\0';
                group_count = 1U;
            }
            number_group_t *group = &groups[group_count - 1U];
            if (group->digits >= NUMBER_DIGITS_MAX) return false;
            group->value = group->value * 10ULL + (unsigned)(c - '0');
            ++group->digits;
            ++total_digits;
            ++index;
            continue;
        }
        if ((c == '.' || c == ',') && index + 1U < remaining &&
            text[index + 1U] >= '0' && text[index + 1U] <= '9') {
            if (group_count >= NUMBER_GROUPS_MAX) return false;
            groups[group_count].value = 0U;
            groups[group_count].digits = 0U;
            groups[group_count].separator = (char)c;
            ++group_count;
            ++index;
            continue;
        }
        break;
    }
    if (group_count == 0U || total_digits > NUMBER_DIGITS_MAX) return false;
    const size_t run_length = index;
    bool percent = false;
    if (index < remaining && text[index] == '%') {
        percent = true;
        ++index;
    }
    *consumed = index;
    if (percent) (void)put_word(writer, "y\u00fczde");

    /* Decimal split: a trailing comma always starts a decimal; a single dot
     * with one or two trailing digits is a decimal too. */
    size_t decimal_at = SIZE_MAX;
    if (group_count > 1U && groups[group_count - 1U].separator == ',') {
        decimal_at = group_count - 2U;
    } else if (group_count == 2U && groups[1].separator == '.' &&
               groups[1].digits <= 2U) {
        decimal_at = 0U;
    }

    if (decimal_at != SIZE_MAX) {
        size_t integer_digits = 0U;
        bool thousands = decimal_at >= 1U;
        for (size_t i = 0U; i <= decimal_at; ++i) integer_digits += groups[i].digits;
        for (size_t i = 1U; i <= decimal_at; ++i) {
            if (groups[i].digits != 3U) thousands = false;
        }
        if (groups[0].digits > 3U) thousands = false;
        if (integer_digits > NUMBER_DIGITS_MAX) return false;
        if (thousands) {
            unsigned long long value = 0ULL;
            for (size_t i = 0U; i <= decimal_at; ++i) {
                for (size_t d = 0U; d < groups[i].digits; ++d) value *= 10ULL;
                value += groups[i].value;
            }
            (void)put_number(writer, value);
        } else if (decimal_at == 0U) {
            (void)put_number(writer, groups[0].value);
        } else {
            for (size_t i = 0U; i <= decimal_at; ++i) {
                (void)put_number(writer, groups[i].value);
            }
        }
        (void)put_word(writer, "virg\u00fcl");
        const number_group_t *fraction = &groups[decimal_at + 1U];
        if (fraction->digits > 1U && fraction->value < 10ULL) {
            /* A leading zero in the fraction is read digit by digit. */
            char text_digits[NUMBER_DIGITS_MAX + 1U];
            (void)snprintf(text_digits, sizeof(text_digits), "%0*llu",
                           (int)fraction->digits, fraction->value);
            (void)put_digits_one_by_one(writer, text_digits, fraction->digits);
        } else {
            (void)put_number(writer, fraction->value);
        }
        return writer->ok;
    }

    bool thousands = group_count > 1U;
    for (size_t i = 1U; i < group_count; ++i) {
        if (groups[i].digits != 3U) thousands = false;
    }
    if (groups[0].digits > 3U) thousands = false;
    if (thousands) {
        unsigned long long value = 0ULL;
        for (size_t i = 0U; i < group_count; ++i) {
            for (size_t d = 0U; d < groups[i].digits; ++d) value *= 10ULL;
            value += groups[i].value;
        }
        /* 1.000.000 keeps the comma-free integer path above; a leading zero
         * group such as 007 is not a thousands separator. */
        (void)put_number(writer, value);
        return writer->ok;
    }
    if (group_count == 1U && groups[0].digits > 1U && groups[0].value < 10ULL) {
        /* 007 is read as three digits, not as seven. */
        char text_digits[NUMBER_DIGITS_MAX + 1U];
        (void)snprintf(text_digits, sizeof(text_digits), "%0*llu",
                       (int)groups[0].digits, groups[0].value);
        return put_digits_one_by_one(writer, text_digits, groups[0].digits);
    }
    if (group_count > 3U) {
        /* More than three groups that are neither thousands nor a decimal is
         * an address or a version, not prose: keep every digit as written. */
        (void)put_bytes(writer, (const char *)text, run_length);
        return writer->ok;
    }
    for (size_t i = 0U; i < group_count; ++i) {
        (void)put_number(writer, groups[i].value);
    }
    return writer->ok;
}

/* Bytes to skip when a line starts with Markdown decoration: ATX heading,
 * block quote, bullet, numbered item or horizontal rule. */
static size_t line_marker_length(const unsigned char *text, size_t remaining)
{
    size_t index = 0U;
    if (remaining >= 3U) {
        const unsigned char rule = text[0];
        if (rule == '-' || rule == '*' || rule == '_') {
            size_t marks = 0U;
            size_t scan = 0U;
            while (scan < remaining && text[scan] != '\n' && text[scan] != '\r') {
                if (text[scan] == rule) ++marks;
                else if (text[scan] != ' ' && text[scan] != '\t') { marks = 0U; break; }
                ++scan;
            }
            if (marks >= 3U) return scan;
        }
    }
    if (text[0] == '#') {
        while (index < remaining && index < 6U && text[index] == '#') ++index;
        if (index < remaining && (text[index] == ' ' || text[index] == '\t')) {
            while (index < remaining &&
                   (text[index] == ' ' || text[index] == '\t')) ++index;
            return index;
        }
        return 0U;
    }
    if (text[0] == '>' &&
        (remaining > 1U && (text[1] == ' ' || text[1] == '\t'))) {
        index = 1U;
        while (index < remaining &&
               (text[index] == ' ' || text[index] == '\t')) ++index;
        return index;
    }
    if ((text[0] == '-' || text[0] == '*' || text[0] == '+') &&
        remaining > 1U && (text[1] == ' ' || text[1] == '\t')) {
        index = 1U;
        while (index < remaining &&
               (text[index] == ' ' || text[index] == '\t')) ++index;
        return index;
    }
    size_t digits = 0U;
    while (digits < remaining && digits < 3U &&
           text[digits] >= '0' && text[digits] <= '9') {
        ++digits;
    }
    if (digits != 0U && digits + 1U < remaining && text[digits] == '.' &&
        (text[digits + 1U] == ' ' || text[digits + 1U] == '\t')) {
        index = digits + 1U;
        while (index < remaining &&
               (text[index] == ' ' || text[index] == '\t')) ++index;
        return index;
    }
    return 0U;
}

bool ykv_text_spoken(const char *input, char *output, size_t output_size)
{
    if (input == NULL || output == NULL || output_size < 2U) return false;
    writer_t writer = {output, output_size, 0U, true};
    output[0] = '\0';
    const unsigned char *text = (const unsigned char *)input;
    const size_t length = strlen(input);
    size_t index = 0U;
    bool at_line_start = true;
    bool token = false;
    while (index < length && writer.ok) {
        unsigned cp = 0U;
        const size_t size = utf8_decode(text + index, length - index, &cp);
        if (size == 0U) {
            ++index;
            continue;
        }
        if (cp == '\r' || cp == '\n') {
            at_line_start = true;
            token = false;
            (void)put_space(&writer);
            index += size;
            continue;
        }
        if (at_line_start) {
            if (cp == ' ' || cp == '\t') {
                index += size;
                continue;
            }
            const size_t marker = line_marker_length(text + index, length - index);
            if (marker != 0U) {
                index += marker;
                continue;
            }
            at_line_start = false;
        }
        if (cp == '*') {
            if (index + 1U < length && text[index + 1U] == '*') index += 2U;
            else index += size;
            token = false;
            continue;
        }
        if (cp == '`' || cp == '~') {
            index += size;
            token = false;
            continue;
        }
        if (cp == '!' && index + 1U < length && text[index + 1U] == '[') {
            index += size;
            token = false;
            continue;
        }
        if (cp == '[') {
            size_t close = index + size;
            while (close < length && text[close] != ']' &&
                   text[close] != '\n' && text[close] != '\r') {
                ++close;
            }
            if (close + 1U < length && text[close] == ']' &&
                text[close + 1U] == '(') {
                size_t target = close + 2U;
                while (target < length && text[target] != ')' &&
                       text[target] != '\n' && text[target] != '\r') {
                    ++target;
                }
                if (target < length && text[target] == ')') {
                    size_t label = index + size;
                    while (label < close) {
                        unsigned label_cp = 0U;
                        const size_t label_size = utf8_decode(
                            text + label, close - label, &label_cp);
                        if (label_size == 0U) {
                            ++label;
                            continue;
                        }
                        (void)put_scalar(&writer, text + label, label_size,
                                         label_cp);
                        label += label_size;
                    }
                    index = target + 1U;
                    token = false;
                    continue;
                }
            }
        }
        if (cp == '<' && index + 1U < length &&
            ((text[index + 1U] >= 'a' && text[index + 1U] <= 'z') ||
             (text[index + 1U] >= 'A' && text[index + 1U] <= 'Z') ||
             text[index + 1U] == '/')) {
            size_t close = index + 1U;
            while (close < length && text[close] != '>') ++close;
            if (close < length) {
                index = close + 1U;
                token = false;
                continue;
            }
        }
        /* A dash or an ellipsis is documented as a hesitation, which sounds like
         * a trailing fragment; a comma is the documented short pause. */
        if (cp == 0x2013U || cp == 0x2014U || cp == 0x2026U) {
            (void)put_comma(&writer);
            token = false;
            index += size;
            continue;
        }
        if (cp == '&') {
            if (length - index >= 6U &&
                memcmp(text + index, "&nbsp;", 6U) == 0) {
                (void)put_space(&writer);
                index += 6U;
            } else if (length - index >= 5U &&
                       memcmp(text + index, "&amp;", 5U) == 0) {
                (void)put_word(&writer, "ve");
                (void)put_space(&writer);
                index += 5U;
            } else {
                (void)put_word(&writer, "ve");
                (void)put_space(&writer);
                index += size;
            }
            token = false;
            continue;
        }
        if (cp == '%') {
            if (index + size < length &&
                text[index + size] >= '0' && text[index + size] <= '9') {
                (void)put_word(&writer, "y\u00fczde");
                index += size;
                token = false;
                continue;
            }
            index += size;
            token = false;
            continue;
        }
        if (cp >= '0' && cp <= '9') {
            if (!token) {
                size_t consumed = 0U;
                if (expand_number(&writer, text + index, length - index,
                                  &consumed) &&
                    consumed != 0U) {
                    index += consumed;
                    token = false;
                    continue;
                }
            }
            (void)put_bytes(&writer, (const char *)(text + index), size);
            token = true;
            index += size;
            continue;
        }
        if (is_space(cp)) {
            (void)put_space(&writer);
            token = false;
            index += size;
            continue;
        }
        {
            const scalar_action_t action = classify_scalar(cp);
            if (action == SCALAR_SPACE) {
                (void)put_space(&writer);
                token = false;
            } else if (action == SCALAR_KEEP) {
                const bool was_token = token;
                if (is_sentence_punctuation(cp) && writer.used != 0U &&
                    writer.out[writer.used - 1U] == ' ') {
                    writer.out[writer.used - 1U] = (char)cp;
                } else {
                    (void)put_bytes(&writer, (const char *)(text + index), size);
                }
                token = is_word_scalar(cp);
                if (is_connector(cp) && was_token) {
                    token = next_is_word_scalar(text + index + size,
                                                length - index - size);
                }
            }
        }
        index += size;
    }
    if (writer.ok && writer.used != 0U &&
        writer.out[writer.used - 1U] == ' ') {
        --writer.used;
        writer.out[writer.used] = '\0';
    }
    return writer.ok && writer.used != 0U;
}

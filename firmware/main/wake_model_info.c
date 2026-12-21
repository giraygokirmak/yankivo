/* Product-owned wrapper for the prebuilt ESP-SR hufzip model metadata parser.
 *
 * The 2.6.2 prebuilt flash_model_info() allocates its info_str copy with
 * heap_caps_calloc(..., MALLOC_CAP_SPIRAM), which fails on this PSRAM-less
 * ESP32 and leaves model_create() with a NULL model_info. The linker wraps
 * calls to flash_model_info so model_create() uses this parser instead.
 * Allocations intentionally use the same plain internal-heap allocator and
 * exact live count/layout expected by model_destroy()'s unconditional free. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define WAKE_MODEL_INFO_EXPECTED \
    "wakenet9_tts2h12v2_Hi,Jason_3_0.630_0.635"
#define WAKE_MODEL_INFO_MAX_LINE 48U

/* ABI-compatible with dl_lib_coefgetter_if.h model_info_t (20 bytes). */
typedef struct {
    int word_num;
    char **word_list;
    int *win_list;
    float *thresh_list;
    char *info_str;
} wake_model_info_t;

static void wake_model_info_free(wake_model_info_t *info)
{
    if (info == NULL) return;
    if (info->word_list != NULL) {
        for (int i = 0; i < info->word_num; ++i) free(info->word_list[i]);
        free(info->word_list);
    }
    free(info->win_list);
    free(info->thresh_list);
    free(info->info_str);
    free(info);
}

/* Copy the first non-comment, non-empty line from the mapped model metadata
 * without trusting its length or NUL termination. Only the fixed packaged
 * Hi,Jason metadata is accepted. */
static bool wake_model_info_line(const char *data, int size, char *line,
                                 size_t line_size, size_t *line_len)
{
    if (data == NULL || size <= 0) return false;
    size_t offset = 0U;
    const size_t total = (size_t)size;
    while (offset < total) {
        if (data[offset] == '#') {
            while (offset < total && data[offset] != '\n') ++offset;
            if (offset < total) ++offset;
            continue;
        }
        if (data[offset] == '\n' || data[offset] == '\r') {
            ++offset;
            continue;
        }
        break;
    }
    if (offset >= total) return false;
    size_t length = 0U;
    while (offset + length < total && data[offset + length] != '\n' &&
           data[offset + length] != '\r') {
        if (length + 1U >= line_size) return false;
        line[length] = data[offset + length];
        ++length;
    }
    line[length] = '\0';
    *line_len = length;
    return length > 0U;
}

static bool wake_model_info_tokenize(char *line, char **tokens, size_t max_tokens,
                                     size_t *count)
{
    size_t found = 0U;
    char *cursor = line;
    while (cursor != NULL) {
        if (found == max_tokens) return false;
        tokens[found++] = cursor;
        char *separator = strchr(cursor, '_');
        if (separator != NULL) {
            *separator = '\0';
            cursor = separator + 1;
        } else {
            cursor = NULL;
        }
    }
    *count = found;
    return true;
}

__attribute__((used, externally_visible, noinline))
wake_model_info_t *__wrap_flash_model_info(const char *data, int size)
{
    char line[WAKE_MODEL_INFO_MAX_LINE];
    size_t line_len = 0U;
    if (!wake_model_info_line(data, size, line, sizeof(line), &line_len)) return NULL;
    if (strcmp(line, WAKE_MODEL_INFO_EXPECTED) != 0) return NULL;

    char tokens_buffer[WAKE_MODEL_INFO_MAX_LINE];
    memcpy(tokens_buffer, line, line_len + 1U);
    char *tokens[6];
    size_t token_count = 0U;
    if (!wake_model_info_tokenize(tokens_buffer, tokens, 6U, &token_count) ||
        token_count != 6U) {
        return NULL;
    }
    if (tokens[2][0] == '\0' || tokens[3][0] < '1' || tokens[3][0] > '9' ||
        tokens[3][1] != '\0') {
        return NULL;
    }
    char *threshold_end = NULL;
    const float threshold1 = strtof(tokens[4], &threshold_end);
    if (threshold_end == tokens[4] || *threshold_end != '\0') return NULL;
    threshold_end = NULL;
    const float threshold2 = strtof(tokens[5], &threshold_end);
    if (threshold_end == tokens[5] || *threshold_end != '\0') return NULL;

    wake_model_info_t *info = (wake_model_info_t *)calloc(1U, sizeof(*info));
    if (info == NULL) return NULL;
    info->word_num = 1;
    info->word_list = (char **)calloc(1U, sizeof(*info->word_list));
    info->win_list = (int *)calloc(1U, sizeof(*info->win_list));
    info->thresh_list = (float *)calloc(2U, sizeof(*info->thresh_list));
    info->info_str = (char *)malloc(line_len + 1U);
    const size_t word_len = strlen(tokens[2]);
    char *word = (char *)malloc(word_len + 1U);
    if (info->word_list == NULL || info->win_list == NULL ||
        info->thresh_list == NULL || info->info_str == NULL || word == NULL) {
        free(word);
        wake_model_info_free(info);
        return NULL;
    }
    info->word_list[0] = word;
    memcpy(word, tokens[2], word_len + 1U);
    memcpy(info->info_str, line, line_len + 1U);
    info->win_list[0] = (int)(tokens[3][0] - '0');
    info->thresh_list[0] = threshold1;
    info->thresh_list[1] = threshold2;
    return info;
}

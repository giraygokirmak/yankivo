#ifndef YKV_TEST_ESP_LOG_H
#define YKV_TEST_ESP_LOG_H
/* Host-test stub: production code may log diagnostics; the mock ignores them.
 * A variadic function (not a sizeof-only macro) evaluates arguments so variables
 * used only in log lines are not reported as set-but-unused under -Werror. */
static inline void ykv_test_log_ignore(const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}
#define ESP_LOGE(...) ykv_test_log_ignore(__VA_ARGS__)
#define ESP_LOGW(...) ykv_test_log_ignore(__VA_ARGS__)
#define ESP_LOGI(...) ykv_test_log_ignore(__VA_ARGS__)
#define ESP_LOGD(...) ykv_test_log_ignore(__VA_ARGS__)
#endif

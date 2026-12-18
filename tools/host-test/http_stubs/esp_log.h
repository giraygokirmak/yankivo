#ifndef YKV_TEST_ESP_LOG_H
#define YKV_TEST_ESP_LOG_H
/* Host-test stub: production code may log diagnostics; the mock ignores them. */
#define ESP_LOGE(tag, format, ...) ((void)(tag), (void)sizeof(format))
#define ESP_LOGW(tag, format, ...) ((void)(tag), (void)sizeof(format))
#define ESP_LOGI(tag, format, ...) ((void)(tag), (void)sizeof(format))
#define ESP_LOGD(tag, format, ...) ((void)(tag), (void)sizeof(format))
#endif

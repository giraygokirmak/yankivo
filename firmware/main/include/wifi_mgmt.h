#ifndef YANKIVO_WIFI_MGMT_H
#define YANKIVO_WIFI_MGMT_H

#include "esp_err.h"
#include "app_config.h"
#include <stdbool.h>
#include <stddef.h>

esp_err_t wifi_mgmt_init(const ykv_app_config_t *config);
bool wifi_mgmt_sta_connected(void);
bool wifi_mgmt_time_synchronized(void);
bool wifi_mgmt_ap_active(void);
void wifi_mgmt_start_fallback_ap(const char *name);
void wifi_mgmt_stop_fallback_ap(void);
const char *wifi_mgmt_sta_ip(char *buf, size_t size);
void wifi_mgmt_poll(void);

#endif

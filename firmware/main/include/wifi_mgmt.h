#ifndef YANKIVO_WIFI_MGMT_H
#define YANKIVO_WIFI_MGMT_H

#include "esp_err.h"
#include "app_config.h"
#include "provisioning.h"
#include <stdbool.h>
#include <stddef.h>

/* setup_ap starts the open setup AP together with a bounded DNS capture
 * responder before the STA join attempt begins. The AP stays up until a STA
 * join obtains an IP address. */
esp_err_t wifi_mgmt_init(const ykv_app_config_t *config, bool setup_ap);
bool wifi_mgmt_sta_connected(void);
bool wifi_mgmt_time_synchronized(void);
bool wifi_mgmt_ap_active(void);
void wifi_mgmt_stop_fallback_ap(void);
const char *wifi_mgmt_sta_ip(char *buf, size_t size);
void wifi_mgmt_poll(void);

/* Visible-network scan bounded by the caller's entry array (max 20 entries). */
esp_err_t wifi_mgmt_scan(ykv_wifi_scan_entry_t *entries, size_t max, size_t *count);
bool wifi_mgmt_sta_rssi(int *rssi);
const char *wifi_mgmt_join_state(void);
const char *wifi_mgmt_last_error(void);

#endif

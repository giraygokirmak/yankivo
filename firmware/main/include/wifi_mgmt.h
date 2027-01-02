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
/* True while a saved STA target exists but has not obtained an IP yet
 * (initial join or retry). Setup-AP indication takes priority over this. */
bool wifi_mgmt_sta_connecting(void);
bool wifi_mgmt_time_synchronized(void);
bool wifi_mgmt_ap_active(void);
void wifi_mgmt_stop_fallback_ap(void);
const char *wifi_mgmt_sta_ip(char *buf, size_t size);
void wifi_mgmt_poll(void);

/* Visible-network scan bounded by the caller's entry array (max 20 entries). */
esp_err_t wifi_mgmt_scan(ykv_wifi_scan_entry_t *entries, size_t max, size_t *count);
bool wifi_mgmt_sta_rssi(int *rssi);
/* Connected-AP link telemetry: BSSID, channel, PHY mode, bandwidth, AID and
 * session connect/disconnect/beacon-timeout counters. Returns false when no
 * AP is associated; session counters are still filled when out != NULL. */
typedef struct {
    bool valid;
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi;
    const char *phy_mode;
    int bandwidth_mhz;
    int aid;
    unsigned connects;
    unsigned disconnects;
    unsigned beacon_timeouts;
    unsigned last_disconnect_reason;
} ykv_wifi_link_info_t;
bool wifi_mgmt_sta_link(ykv_wifi_link_info_t *info);
const char *wifi_mgmt_join_state(void);
const char *wifi_mgmt_last_error(void);

#endif

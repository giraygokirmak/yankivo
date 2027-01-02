#include "wifi_mgmt.h"
#include "captive_portal.h"
#include "airplay.h"
#include "airplay_proto.h"
#include "status_led.h"
#include "uart_bridge.h"

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "mdns.h"

#include <stdlib.h>
#include <time.h>
#include <stdio.h>
#include <string.h>

#define JOIN_TIMEOUT_MS 20000U

static volatile bool s_sta_connected;
static volatile bool s_ap_active;
/* sntp_get_sync_status() is one-shot: reading COMPLETED resets it. Latch the
 * first completed SNTP sync so repeated prerequisite checks in the main loop,
 * wake task and turn path do not consume the status and then see "not synced". */
static volatile bool s_time_synchronized;
static bool s_mdns_started;
static bool s_has_target;
static char s_sta_ip_text[16];
static char s_device_name[33];
static char s_last_error[24];
static TimerHandle_t s_retry_timer;
static uint32_t s_retry_s = 1U;
static TickType_t s_connect_tick;
/* Connected-AP link telemetry. The event data is copied at event time because
 * the event payload is only valid inside the handler. */
static uint8_t s_link_bssid[6];
static bool s_link_bssid_valid;
static uint8_t s_link_channel;
static uint16_t s_link_aid;
static volatile unsigned s_link_connects;
static volatile unsigned s_link_disconnects;
static volatile unsigned s_link_beacon_timeouts;
static volatile unsigned s_link_last_disconnect_reason;

static const char *device_hostname(void)
{
    return s_device_name[0] != '\0' ? s_device_name : "yankivo";
}

static void apply_mdns(void)
{
    if (s_mdns_started || mdns_init() != ESP_OK) {
        if (!s_mdns_started) uart_bridge_logf("mDNS unavailable; use the advertised device IP");
        return;
    }
    s_mdns_started = true;
    const char *name = device_hostname();
    if (mdns_hostname_set(name) == ESP_OK) {
        (void)mdns_instance_name_set(name);
        (void)mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        uart_bridge_logf("Portal mDNS: http://%s.local", name);
    }
    /* AirPlay (RAOP, AirPlay 1) advertisement: iOS/macOS/Apple Music and
     * pyatv browse _raop._tcp and read the instance name (MAC@Name) plus the
     * AirPlay 1 TXT records below. The MAC-derived device id keeps the mDNS
     * instance, RTSP /info deviceID, Apple-Challenge response and diagnostics
     * consistent. */
    airplay_set_device_name(name);
    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) memset(mac, 0, sizeof(mac));
    char device_id[16];
    char instance[96];
    airplay_format_device_id(mac, device_id, sizeof(device_id));
    airplay_raop_instance(mac, airplay_device_name(), instance, sizeof(instance));
    mdns_txt_item_t raop_txt[] = {
        {"txtvers", "1"},
        {"ch", "2"},
        {"cn", "0,1"},
        {"et", "0,1"},
        {"sv", "false"},
        {"da", "true"},
        {"sr", "44100"},
        {"ss", "16"},
        {"pw", "false"},
        {"vn", "65537"},
        {"tp", "TCP,UDP"},
        {"vs", "105.1"},
        {"am", "Yankivo1,1"},
        {"sf", "0x4"},
        {"md", "0,2"},
        {"ek", "1"},
        {"fv", "yankivo-1.0"},
    };
    const esp_err_t raop_err = mdns_service_add(
        instance, "_raop", "_tcp", 5000, raop_txt,
        sizeof(raop_txt) / sizeof(raop_txt[0]));
    if (raop_err == ESP_OK) {
        uart_bridge_logf("AirPlay mDNS: _raop._tcp port=5000 instance=%s",
                         instance);
    } else {
        uart_bridge_logf("AirPlay mDNS registration failed: %ld",
                         (long)raop_err);
    }
    (void)device_id;
}

static void retry_timer_callback(TimerHandle_t timer)
{
    (void)timer;
    if (!s_sta_connected) (void)esp_wifi_connect();
}

static void schedule_retry(void)
{
    if (s_retry_timer == NULL) return;
    (void)xTimerChangePeriod(s_retry_timer, pdMS_TO_TICKS(s_retry_s * 1000U),
                             pdMS_TO_TICKS(100));
    if (s_retry_s < 60U) {
        s_retry_s *= 2U;
        if (s_retry_s > 60U) s_retry_s = 60U;
    }
}

static const char *disconnect_error_name(uint8_t reason)
{
    switch ((wifi_err_reason_t)reason) {
    case WIFI_REASON_NO_AP_FOUND:
        return "ap_not_found";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
        return "auth_failed";
    case WIFI_REASON_ASSOC_FAIL:
    case WIFI_REASON_ASSOC_EXPIRE:
        return "join_failed";
    default:
        return "disconnected";
    }
}

/* DHCP option 114 must remain valid for the whole DHCP server lifetime. */
static const char kCaptivePortalUri[] = "http://192.168.4.1/";

static esp_err_t configure_ap_dhcp_dns(void)
{
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (ap == NULL) return ESP_ERR_INVALID_STATE;
    esp_netif_dns_info_t dns;
    memset(&dns, 0, sizeof(dns));
    /* IPv6-capable build: ip_addr_t is a union; IP_ADDR4 takes ip_addr_t*. */
    IP_ADDR4(&dns.ip, 192, 168, 4, 1);
    /* Stop our own DHCP server (not the client) to change options atomically. */
    (void)esp_netif_dhcps_stop(ap);
    esp_err_t result = esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns);
    if (result == ESP_OK) {
        const uint8_t offer_dns = 1U;
        result = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET,
                                        ESP_NETIF_DOMAIN_NAME_SERVER,
                                        (void *)&offer_dns, sizeof(offer_dns));
    }
    if (result == ESP_OK) {
        /* Modern Windows/Android/iOS clients prefer the explicit captive-portal
         * URI over probe-based detection; both paths remain active. */
        result = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET,
                                        ESP_NETIF_CAPTIVEPORTAL_URI,
                                        (void *)kCaptivePortalUri,
                                        (uint32_t)(sizeof(kCaptivePortalUri) - 1U));
    }
    (void)esp_netif_dhcps_start(ap);
    return result;
}

static const char *phy_mode_name(uint8_t phy_11b, uint8_t phy_11g,
                                 uint8_t phy_11n, uint8_t phy_11a,
                                 uint8_t phy_11ac, uint8_t phy_11ax)
{
    if (phy_11ax) return "11ax";
    if (phy_11ac) return "11ac";
    if (phy_11n) return "11n";
    if (phy_11a) return "11a";
    if (phy_11g) return "11g";
    if (phy_11b) return "11b";
    return "unknown";
}

static const char *negotiated_phy_name(wifi_phy_mode_t mode)
{
    switch (mode) {
    case WIFI_PHY_MODE_LR: return "lr";
    case WIFI_PHY_MODE_11B: return "11b";
    case WIFI_PHY_MODE_11G: return "11g";
    case WIFI_PHY_MODE_11A: return "11a";
    case WIFI_PHY_MODE_HT20: return "ht20";
    case WIFI_PHY_MODE_HT40: return "ht40";
    case WIFI_PHY_MODE_HE20: return "he20";
    case WIFI_PHY_MODE_VHT20: return "vht20";
    default: return "unknown";
    }
}

static int bandwidth_mhz(wifi_bandwidth_t bandwidth)
{
    switch (bandwidth) {
    case WIFI_BW_HT20: return 20;
    case WIFI_BW_HT40: return 40;
    case WIFI_BW80: return 80;
    case WIFI_BW160: return 160;
    default: return 0;
    }
}

static void format_bssid(const uint8_t bssid[6], char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U) return;
    (void)snprintf(out, out_size, "%02x:%02x:%02x:%02x:%02x:%02x",
                   bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
}

static void on_sta_connected(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const wifi_event_sta_connected_t *event =
        (const wifi_event_sta_connected_t *)data;
    ++s_link_connects;
    if (event != NULL) {
        memcpy(s_link_bssid, event->bssid, sizeof(s_link_bssid));
        s_link_bssid_valid = true;
        s_link_channel = event->channel;
        s_link_aid = event->aid;
        char bssid[24];
        format_bssid(event->bssid, bssid, sizeof(bssid));
        uart_bridge_logf("STA link: bssid=%s channel=%u aid=%u authmode=%d connects=%u",
                         bssid, (unsigned)event->channel, (unsigned)event->aid,
                         (int)event->authmode, s_link_connects);
    }
}

static void on_sta_beacon_timeout(void *arg, esp_event_base_t base, int32_t id,
                                  void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    ++s_link_beacon_timeouts;
    uart_bridge_logf("STA beacon timeout count=%u linked=%u",
                     s_link_beacon_timeouts, s_sta_connected ? 1U : 0U);
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)data;
    if (event->esp_netif != esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) return;
    s_sta_connected = true;
    s_retry_s = 1U;
    s_connect_tick = 0;
    s_last_error[0] = '\0';
    status_led_clear_error_events();
    (void)xTimerStop(s_retry_timer, pdMS_TO_TICKS(100));
    (void)snprintf(s_sta_ip_text, sizeof(s_sta_ip_text), IPSTR, IP2STR(&event->ip_info.ip));
    wifi_mgmt_stop_fallback_ap();
    status_led_notify_wifi_connected();
    uart_bridge_logf("STA ready: %s; portal http://%s", s_sta_ip_text, s_sta_ip_text);
    ykv_wifi_link_info_t link;
    if (wifi_mgmt_sta_link(&link) && link.valid) {
        char bssid[24];
        format_bssid(link.bssid, bssid, sizeof(bssid));
        uart_bridge_logf("STA link ready: bssid=%s channel=%u phy=%s bw=%d "
                         "rssi=%d aid=%d connects=%u disconnects=%u beacon_timeouts=%u",
                         bssid, (unsigned)link.channel, link.phy_mode,
                         link.bandwidth_mhz, (int)link.rssi, link.aid,
                         link.connects, link.disconnects, link.beacon_timeouts);
    }
    apply_mdns();
}

static void on_sta_disconnect(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const wifi_event_sta_disconnected_t *event = (const wifi_event_sta_disconnected_t *)data;
    const bool had_connection = s_sta_connected;
    const uint8_t reason = event != NULL ? event->reason : 0U;
    ++s_link_disconnects;
    s_link_last_disconnect_reason = reason;
    s_sta_connected = false;
    status_led_report_error();
    (void)snprintf(s_last_error, sizeof(s_last_error), "%s", disconnect_error_name(reason));
    char bssid[24] = "-";
    if (event != NULL) format_bssid(event->bssid, bssid, sizeof(bssid));
    uart_bridge_logf("STA down reason=%u (%s, %s); bssid=%s rssi=%d disconnects=%u; "
                     "retry scheduled, AP %s",
                     (unsigned)reason, s_last_error,
                     had_connection ? "runtime" : "join",
                     bssid, event != NULL ? (int)event->rssi : 0,
                     s_link_disconnects,
                     s_ap_active ? "kept open" : "closed");
    schedule_retry();
}

static void on_ap_start(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    s_ap_active = true;
}

esp_err_t wifi_mgmt_init(const ykv_app_config_t *config, bool setup_ap)
{
    if (config == NULL) return ESP_ERR_INVALID_ARG;
    s_sta_connected = false;
    s_ap_active = false;
    s_mdns_started = false;
    s_last_error[0] = '\0';
    s_retry_s = 1U;
    s_connect_tick = 0;
    s_has_target = config->network.ssid[0] != '\0';
    (void)strncpy(s_device_name, config->network.device_name, sizeof(s_device_name) - 1U);
    s_device_name[sizeof(s_device_name) - 1U] = '\0';
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_t *ap_netif = setup_ap ? esp_netif_create_default_wifi_ap() : NULL;
    /* Hostname comes from the portal "Cihaz adi" (wifi.device_name) field, not
     * the IDF default "espressif"; set it before start so DHCP offers use it. */
    const char *hostname = device_hostname();
    if (sta_netif != NULL && esp_netif_set_hostname(sta_netif, hostname) != ESP_OK) {
        uart_bridge_logf("STA hostname could not be set");
    }
    if (ap_netif != NULL && esp_netif_set_hostname(ap_netif, hostname) != ESP_OK) {
        uart_bridge_logf("AP hostname could not be set");
    }
    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init_config);
    if (err != ESP_OK) return err;
    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                              on_got_ip, NULL, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                                  on_sta_disconnect, NULL, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_AP_START,
                                                  on_ap_start, NULL, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED,
                                                  on_sta_connected, NULL, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_BEACON_TIMEOUT,
                                                  on_sta_beacon_timeout, NULL, NULL);
    }
    if (err != ESP_OK) return err;
    s_retry_timer = xTimerCreate("wifi_retry", pdMS_TO_TICKS(1000), pdFALSE, NULL,
                                 retry_timer_callback);
    if (s_retry_timer == NULL) return ESP_ERR_NO_MEM;

    wifi_config_t wifi = {0};
    (void)strncpy((char *)wifi.sta.ssid, config->network.ssid, sizeof(wifi.sta.ssid) - 1U);
    (void)strncpy((char *)wifi.sta.password, config->network.password,
                  sizeof(wifi.sta.password) - 1U);
    /* WPA3-SAE capable with WPA2 transition; PMF capable, not forced so
     * existing WPA2 APs keep joining. Threshold stays WPA2 for a secured
     * target because SAE is attempted when the AP advertises it. */
    wifi.sta.threshold.authmode = config->network.password[0] != '\0'
                                      ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wifi.sta.pmf_cfg.capable = true;
    wifi.sta.pmf_cfg.required = false;
    wifi.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    wifi.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifi.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    wifi_config_t ap = {0};
    if (setup_ap) {
        const char *ssid = "yankivo-setup";
        (void)snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", ssid);
        ap.ap.ssid_len = (uint8_t)strlen(ssid);
        ap.ap.channel = 6;
        ap.ap.authmode = WIFI_AUTH_OPEN; /* Accepted setup-LAN risk; no Wi-Fi key. */
        ap.ap.max_connection = 2;
        ap.ap.beacon_interval = 100;
    }

    err = esp_wifi_set_mode(setup_ap ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &wifi);
    if (err == ESP_OK && setup_ap) err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (err == ESP_OK) err = esp_wifi_start();
    /* Mains-powered audio device: disable modem power save so long portal
     * audio streams do not hit Wi-Fi sleep latency spikes. */
    if (err == ESP_OK) err = esp_wifi_set_ps(WIFI_PS_NONE);
    if (err == ESP_OK && setup_ap) {
        s_ap_active = true;
        const esp_err_t dns_err = configure_ap_dhcp_dns();
        if (dns_err != ESP_OK) uart_bridge_logf("Setup AP DHCP options failed: %ld", (long)dns_err);
        if (captive_portal_start() != ESP_OK) uart_bridge_logf("Captive DNS start failed");
        uart_bridge_logf("Setup AP %s at http://192.168.4.1", "ready");
    }
    if (err == ESP_OK && s_has_target) {
        s_connect_tick = xTaskGetTickCount();
        const esp_err_t connected = esp_wifi_connect();
        if (connected != ESP_OK && connected != ESP_ERR_WIFI_CONN) return connected;
        schedule_retry();
    }
    return err;
}

void wifi_mgmt_stop_fallback_ap(void)
{
    if (!s_ap_active) return;
    if (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) {
        s_ap_active = false;
        captive_portal_stop();
    }
}

bool wifi_mgmt_sta_connected(void)
{
    return s_sta_connected;
}

bool wifi_mgmt_sta_connecting(void)
{
    return s_has_target && !s_sta_connected;
}

bool wifi_mgmt_time_synchronized(void)
{
    if (!s_sta_connected) return false;
    if (!s_time_synchronized &&
        sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
        s_time_synchronized = true;
    }
    return s_time_synchronized && time(NULL) >= (time_t)1767225600;
}

bool wifi_mgmt_ap_active(void)
{
    return s_ap_active;
}

const char *wifi_mgmt_sta_ip(char *buf, size_t size)
{
    if (buf == NULL || size == 0U) return NULL;
    (void)snprintf(buf, size, "%s", s_sta_ip_text);
    return buf;
}

const char *wifi_mgmt_join_state(void)
{
    if (s_sta_connected) return "connected";
    if (s_last_error[0] != '\0') return "failed";
    if (s_ap_active) return "joining";
    if (s_has_target) return "connecting";
    return "idle";
}

const char *wifi_mgmt_last_error(void)
{
    return s_last_error;
}

esp_err_t wifi_mgmt_scan(ykv_wifi_scan_entry_t *entries, size_t max, size_t *count)
{
    if (entries == NULL || count == NULL || max == 0U) return ESP_ERR_INVALID_ARG;
    *count = 0U;
    if (max > YKV_PROVISION_SCAN_MAX) max = YKV_PROVISION_SCAN_MAX;
    wifi_scan_config_t config;
    memset(&config, 0, sizeof(config));
    config.show_hidden = false;
    esp_err_t err = esp_wifi_scan_start(&config, true);
    if (err != ESP_OK) return err;
    uint16_t found = 0U;
    err = esp_wifi_scan_get_ap_num(&found);
    if (err != ESP_OK) return err;
    if (found == 0U) return ESP_OK;
    if (found > max) found = (uint16_t)max;
    wifi_ap_record_t *records = (wifi_ap_record_t *)calloc(found, sizeof(*records));
    if (records == NULL) return ESP_ERR_NO_MEM;
    uint16_t received = found;
    err = esp_wifi_scan_get_ap_records(&received, records);
    if (err != ESP_OK) {
        free(records);
        return err;
    }
    size_t used = 0U;
    for (uint16_t i = 0U; i < received && used < max; ++i) {
        char ssid[sizeof(records[i].ssid) + 1U];
        memcpy(ssid, records[i].ssid, sizeof(records[i].ssid));
        ssid[sizeof(records[i].ssid)] = '\0';
        if (ssid[0] == '\0') continue;
        ykv_wifi_scan_entry_t entry;
        memset(&entry, 0, sizeof(entry));
        (void)snprintf(entry.ssid, sizeof(entry.ssid), "%s", ssid);
        entry.rssi = records[i].rssi;
        entry.secure = records[i].authmode != WIFI_AUTH_OPEN;
        /* Descending RSSI keeps the strongest network first for the portal. */
        size_t at = used;
        while (at > 0U && entries[at - 1U].rssi < entry.rssi) {
            entries[at] = entries[at - 1U];
            --at;
        }
        entries[at] = entry;
        ++used;
    }
    free(records);
    *count = used;
    return ESP_OK;
}

bool wifi_mgmt_sta_rssi(int *rssi)
{
    if (rssi == NULL || !s_sta_connected) return false;
    wifi_ap_record_t info;
    memset(&info, 0, sizeof(info));
    if (esp_wifi_sta_get_ap_info(&info) != ESP_OK) return false;
    *rssi = info.rssi;
    return true;
}

bool wifi_mgmt_sta_link(ykv_wifi_link_info_t *info)
{
    if (info == NULL) return false;
    memset(info, 0, sizeof(*info));
    info->connects = s_link_connects;
    info->disconnects = s_link_disconnects;
    info->beacon_timeouts = s_link_beacon_timeouts;
    info->last_disconnect_reason = s_link_last_disconnect_reason;
    if (!s_sta_connected) return false;
    wifi_ap_record_t ap;
    memset(&ap, 0, sizeof(ap));
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    memcpy(info->bssid, ap.bssid, sizeof(info->bssid));
    info->channel = ap.primary;
    info->rssi = ap.rssi;
    info->aid = (int)s_link_aid;
    info->phy_mode = phy_mode_name(ap.phy_11b, ap.phy_11g, ap.phy_11n,
                                   ap.phy_11a, ap.phy_11ac, ap.phy_11ax);
    wifi_phy_mode_t negotiated = WIFI_PHY_MODE_11B;
    if (esp_wifi_sta_get_negotiated_phymode(&negotiated) == ESP_OK) {
        info->phy_mode = negotiated_phy_name(negotiated);
    }
    wifi_bandwidth_t bandwidth = ap.bandwidth;
    if (bandwidth == 0) {
        (void)esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth);
    }
    info->bandwidth_mhz = bandwidth_mhz(bandwidth);
    info->valid = true;
    return true;
}

void wifi_mgmt_poll(void)
{
    /* A verified device that later loses Wi-Fi retries with exponential backoff
     * and never reopens the AP. The AP only remains open from boot while an
     * unverified configuration is being joined. */
    if (s_ap_active && !s_sta_connected && s_has_target && s_last_error[0] == '\0' &&
        s_connect_tick != 0) {
        const TickType_t elapsed = xTaskGetTickCount() - s_connect_tick;
        if ((uint32_t)elapsed * portTICK_PERIOD_MS >= JOIN_TIMEOUT_MS) {
            (void)snprintf(s_last_error, sizeof(s_last_error), "%s", "join_timeout");
            uart_bridge_logf("STA join timed out; setup AP remains open");
        }
    }
}

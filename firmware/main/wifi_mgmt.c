#include "wifi_mgmt.h"
#include "uart_bridge.h"

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "mdns.h"

#include <time.h>
#include <stdio.h>
#include <string.h>

static volatile bool s_sta_connected;
static volatile bool s_ap_active;
static bool s_mdns_started;
static char s_sta_ip_text[16];
static char s_device_name[33];
static TimerHandle_t s_retry_timer;
static uint32_t s_retry_s = 1U;

static void apply_mdns(void)
{
    if (s_mdns_started || mdns_init() != ESP_OK) {
        if (!s_mdns_started) uart_bridge_logf("mDNS unavailable; use the advertised device IP");
        return;
    }
    s_mdns_started = true;
    const char *name = s_device_name[0] != '\0' ? s_device_name : "yankivo";
    if (mdns_hostname_set(name) == ESP_OK) {
        (void)mdns_instance_name_set("Yankivo Faz1");
        (void)mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        uart_bridge_logf("Portal mDNS: http://%s.local", name);
    }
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

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)data;
    if (event->esp_netif != esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) return;
    s_sta_connected = true;
    s_retry_s = 1U;
    (void)xTimerStop(s_retry_timer, pdMS_TO_TICKS(100));
    (void)snprintf(s_sta_ip_text, sizeof(s_sta_ip_text), IPSTR, IP2STR(&event->ip_info.ip));
    wifi_mgmt_stop_fallback_ap();
    uart_bridge_logf("STA ready: %s; portal http://%s", s_sta_ip_text, s_sta_ip_text);
    apply_mdns();
}

static void on_sta_disconnect(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    const bool had_connection = s_sta_connected;
    s_sta_connected = false;
    uart_bridge_logf("STA down (%s); retry scheduled, no AP reopen",
                     had_connection ? "runtime" : "join");
    schedule_retry();
}

static void on_ap_start(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    s_ap_active = true;
    apply_mdns();
}

esp_err_t wifi_mgmt_init(const ykv_app_config_t *config)
{
    if (config == NULL) return ESP_ERR_INVALID_ARG;
    (void)strncpy(s_device_name, config->network.device_name, sizeof(s_device_name) - 1U);
    s_device_name[sizeof(s_device_name) - 1U] = '\0';
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    (void)esp_netif_create_default_wifi_sta();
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
    if (err != ESP_OK) return err;
    s_retry_timer = xTimerCreate("wifi_retry", pdMS_TO_TICKS(1000), pdFALSE, NULL,
                                 retry_timer_callback);
    if (s_retry_timer == NULL) return ESP_ERR_NO_MEM;

    wifi_config_t wifi = {0};
    (void)strncpy((char *)wifi.sta.ssid, config->network.ssid, sizeof(wifi.sta.ssid) - 1U);
    (void)strncpy((char *)wifi.sta.password, config->network.password,
                  sizeof(wifi.sta.password) - 1U);
    wifi.sta.threshold.authmode = config->network.password[0] != '\0'
                                      ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wifi.sta.pmf_cfg.capable = true;
    wifi.sta.pmf_cfg.required = false;
    wifi.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifi.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &wifi);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err == ESP_OK && config->network.ssid[0] != '\0') {
        const esp_err_t connected = esp_wifi_connect();
        if (connected != ESP_OK && connected != ESP_ERR_WIFI_CONN) return connected;
        schedule_retry();
    }
    return err;
}

void wifi_mgmt_start_fallback_ap(const char *name)
{
    if (s_ap_active) return;
    (void)esp_netif_create_default_wifi_ap();
    wifi_config_t ap = {0};
    const char *ssid = (name != NULL && *name != '\0') ? name : "yankivo-setup";
    (void)snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", ssid);
    ap.ap.ssid_len = (uint8_t)strlen(ssid);
    ap.ap.channel = 6;
    ap.ap.authmode = WIFI_AUTH_OPEN; /* Accepted setup-LAN risk; no Wi-Fi key. */
    ap.ap.max_connection = 2;
    ap.ap.beacon_interval = 100;
    const esp_err_t mode_result = esp_wifi_set_mode(WIFI_MODE_APSTA);
    const esp_err_t config_result = mode_result == ESP_OK
                                        ? esp_wifi_set_config(WIFI_IF_AP, &ap) : mode_result;
    const esp_err_t start_result = config_result == ESP_OK ? esp_wifi_start() : config_result;
    s_ap_active = start_result == ESP_OK;
    uart_bridge_logf("Setup AP %s at http://192.168.4.1",
                     s_ap_active ? "ready" : "failed");
}

void wifi_mgmt_stop_fallback_ap(void)
{
    if (!s_ap_active) return;
    if (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) s_ap_active = false;
}

bool wifi_mgmt_sta_connected(void)
{
    return s_sta_connected;
}

bool wifi_mgmt_time_synchronized(void)
{
    return s_sta_connected && time(NULL) >= (time_t)1767225600 &&
           sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED;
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

void wifi_mgmt_poll(void)
{
    /* Only app_main opens the first-install setup AP. After a valid published
     * configuration exists, joins and later outages just use bounded retries;
     * neither boot/join timeout nor a runtime disconnect opens an AP. */
}

#ifndef YANKIVO_PROVISIONING_H
#define YANKIVO_PROVISIONING_H

/* Host-testable pure helpers for the first-setup captive portal, Wi-Fi scan
 * JSON and diagnostics JSON. None of these perform network I/O. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YKV_PROVISION_SCAN_MAX 20U
#define YKV_PROVISION_SSID_MAX 32U

typedef struct {
    char ssid[YKV_PROVISION_SSID_MAX + 1U];
    int8_t rssi;
    bool secure;
} ykv_wifi_scan_entry_t;

/* Common captive-portal probe path (query/fragment already stripped). */
bool ykv_captive_probe_path(const char *path);
const char *ykv_captive_redirect_url(void);

/* Builds a DNS response for a single-question IN query: an A record for type A,
 * or a NOERROR/NODATA reply for other types (AAAA, HTTPS/SVCB, ...). Returns
 * the response length in bytes, or 0 for malformed/truncated/non-IN queries
 * (caller then ignores the datagram). Response buffer must hold at least
 * query_len + 16 bytes for A queries; capacity is checked. */
size_t ykv_dns_build_response(const uint8_t *query, size_t query_len,
                              const uint8_t ip[4], uint8_t *response,
                              size_t capacity);

bool ykv_provision_scan_json(const ykv_wifi_scan_entry_t *entries, size_t count,
                             char *output, size_t output_size);

/* Escapes a UTF-8 string as a JSON string body (without surrounding quotes). */
bool ykv_json_escape(const char *input, char *output, size_t output_size);

/* Optional memory-plan counters appended as a "memory" object in the
 * diagnostics JSON (internal SRAM vs PSRAM free/largest). A NULL argument
 * omits the object. */
typedef struct {
    size_t internal_free;
    size_t internal_largest;
    size_t psram_free;
    size_t psram_largest;
    size_t total_free;
} ykv_provision_memory_diag_t;

bool ykv_provision_diagnostics_json(
    char *output, size_t output_size,
    const char *firmware_version,
    bool sta_connected, bool ap_active,
    const char *ip_address,
    bool rssi_valid, int rssi,
    const char *join_state, const char *last_error,
    uint32_t generation, uint32_t free_heap, size_t portal_asset_bytes,
    const char *ota_slot, const char *ota_state, bool ota_rollback_possible,
    const ykv_provision_memory_diag_t *memory);

/* Optional AirPlay (RAOP) receiver status/error fields appended to the
 * existing diagnostics JSON object (the receiver_state/error_code/error_detail
 * keys). A NULL airplay argument means no AirPlay fields are added. */
typedef struct {
    const char *receiver_state;
    const char *media_state;
    const char *error_code;
    const char *error_detail;
    const char *device_name;
    const char *device_id;
    bool tcp_ready;
    bool active;
    bool parked;
    bool encrypted;
    unsigned connections;
} ykv_provision_airplay_diag_t;

bool ykv_provision_diagnostics_airplay_json(
    char *output, size_t output_size,
    const char *firmware_version,
    bool sta_connected, bool ap_active,
    const char *ip_address,
    bool rssi_valid, int rssi,
    const char *join_state, const char *last_error,
    uint32_t generation, uint32_t free_heap, size_t portal_asset_bytes,
    const char *ota_slot, const char *ota_state, bool ota_rollback_possible,
    const ykv_provision_memory_diag_t *memory,
    const ykv_provision_airplay_diag_t *airplay);

/* Optional connected-AP link telemetry appended as a "wifi_link" object in
 * the diagnostics JSON. A NULL argument omits the object; a non-NULL object
 * with valid=false reports only the session counters (no connected AP). */
typedef struct {
    bool valid;
    const char *bssid;          /* "aa:bb:cc:dd:ee:ff" */
    int channel;
    int rssi;
    const char *phy;            /* "11b", "11g", "ht20", "vht20", ... */
    int bandwidth_mhz;
    int aid;
    unsigned connects;
    unsigned disconnects;
    unsigned beacon_timeouts;
    unsigned last_disconnect_reason;
} ykv_provision_wifi_link_diag_t;

bool ykv_provision_diagnostics_full_json(
    char *output, size_t output_size,
    const char *firmware_version,
    bool sta_connected, bool ap_active,
    const char *ip_address,
    bool rssi_valid, int rssi,
    const char *join_state, const char *last_error,
    uint32_t generation, uint32_t free_heap, size_t portal_asset_bytes,
    const char *ota_slot, const char *ota_state, bool ota_rollback_possible,
    const ykv_provision_memory_diag_t *memory,
    const ykv_provision_airplay_diag_t *airplay,
    const ykv_provision_wifi_link_diag_t *wifi_link);

#ifdef __cplusplus
}
#endif
#endif

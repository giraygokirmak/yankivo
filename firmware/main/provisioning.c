#include "provisioning.h"

#include <stdio.h>
#include <string.h>

static const char *const kCaptiveProbes[] = {
    "/generate_204",
    "/gen_204",
    "/hotspot-detect.html",
    "/library/test/success.html",
    "/hotspotdetect",
    "/success.txt",
    "/connecttest.txt",
    "/ncsi.txt",
    "/redirect",
    "/fwlink",
    "/captiveportal",
    "/canonical.html",
};

bool ykv_captive_probe_path(const char *path)
{
    if (path == NULL) return false;
    char clean[128];
    size_t length = 0U;
    while (path[length] != '\0' && path[length] != '?' && path[length] != '#') {
        if (length + 1U >= sizeof(clean)) return false;
        clean[length] = path[length];
        ++length;
    }
    clean[length] = '\0';
    for (size_t i = 0; i < sizeof(kCaptiveProbes) / sizeof(kCaptiveProbes[0]); ++i) {
        if (strcmp(clean, kCaptiveProbes[i]) == 0) return true;
    }
    return false;
}

const char *ykv_captive_redirect_url(void)
{
    return "http://192.168.4.1/";
}

bool ykv_json_escape(const char *input, char *output, size_t output_size)
{
    if (input == NULL || output == NULL || output_size == 0U) return false;
    size_t used = 0U;
    for (size_t i = 0U; input[i] != '\0'; ++i) {
        const unsigned char c = (unsigned char)input[i];
        if (c == '"' || c == '\\') {
            if (used + 2U >= output_size) return false;
            output[used++] = '\\';
            output[used++] = (char)c;
        } else if (c < 0x20U || c == 0x7fU) {
            if (used + 6U >= output_size) return false;
            const int written = snprintf(output + used, output_size - used, "\\u%04x", c);
            if (written != 6) return false;
            used += 6U;
        } else {
            if (used + 1U >= output_size) return false;
            output[used++] = (char)c;
        }
    }
    output[used] = '\0';
    return true;
}

static uint16_t read_u16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void write_u16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)(value & 0xffU);
}

size_t ykv_dns_build_response(const uint8_t *query, size_t query_len,
                              const uint8_t ip[4], uint8_t *response,
                              size_t capacity)
{
    if (query == NULL || ip == NULL || response == NULL || query_len < 12U ||
        query_len > 512U) {
        return 0U;
    }
    const uint16_t flags = read_u16(query + 2U);
    if ((flags & 0x8000U) != 0U) return 0U; /* not a query */
    if (read_u16(query + 4U) != 1U) return 0U; /* exactly one question */
    size_t offset = 12U;
    for (;;) {
        if (offset >= query_len) return 0U;
        const uint8_t label = query[offset++];
        if (label == 0U) break;
        if ((label & 0xc0U) != 0U) return 0U; /* no compressed names in queries */
        if (label > 63U || offset + label > query_len) return 0U;
        offset += label;
    }
    if (offset + 4U > query_len) return 0U;
    const uint16_t qtype = read_u16(query + offset);
    const uint16_t qclass = read_u16(query + offset + 2U);
    offset += 4U;
    if (qclass != 1U) return 0U; /* only Internet-class queries */
    const size_t question_end = offset;
    const bool answer_a = qtype == 1U;
    const size_t response_len = question_end + (answer_a ? 16U : 0U);
    if (response_len > capacity) return 0U;
    memcpy(response, query, question_end);
    write_u16(response + 2U, (uint16_t)(0x8180U | (flags & 0x0100U)));
    write_u16(response + 4U, 1U);
    write_u16(response + 6U, answer_a ? 1U : 0U);
    write_u16(response + 8U, 0U);
    write_u16(response + 10U, 0U);
    if (answer_a) {
        uint8_t *answer = response + question_end;
        answer[0] = 0xc0U;
        answer[1] = 0x0cU;
        write_u16(answer + 2U, 1U);
        write_u16(answer + 4U, 1U);
        answer[6] = 0U;
        answer[7] = 0U;
        answer[8] = 0U;
        answer[9] = 60U;
        write_u16(answer + 10U, 4U);
        memcpy(answer + 12U, ip, 4U);
    }
    /* Non-A types (AAAA, HTTPS/SVCB, ...) get an empty NOERROR/NODATA reply so
     * dual-stack resolvers fall back to the captured A record without stalling. */
    return response_len;
}

bool ykv_provision_scan_json(const ykv_wifi_scan_entry_t *entries, size_t count,
                             char *output, size_t output_size)
{
    if (output == NULL || output_size == 0U ||
        (count > 0U && entries == NULL) || count > YKV_PROVISION_SCAN_MAX) {
        return false;
    }
    size_t used = (size_t)snprintf(output, output_size, "{\"networks\":[");
    if (used >= output_size) return false;
    for (size_t i = 0U; i < count; ++i) {
        char escaped[YKV_PROVISION_SSID_MAX * 6U + 1U];
        if (!ykv_json_escape(entries[i].ssid, escaped, sizeof(escaped))) return false;
        const int written = snprintf(output + used, output_size - used,
                                     "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%s}",
                                     i == 0U ? "" : ",", escaped,
                                     (int)entries[i].rssi,
                                     entries[i].secure ? "true" : "false");
        if (written < 0 || (size_t)written >= output_size - used) return false;
        used += (size_t)written;
    }
    const int written = snprintf(output + used, output_size - used, "]}");
    return written == 2 && (size_t)written < output_size - used;
}

bool ykv_provision_diagnostics_json(
    char *output, size_t output_size,
    const char *firmware_version,
    bool sta_connected, bool ap_active,
    const char *ip_address,
    bool rssi_valid, int rssi,
    const char *join_state, const char *last_error,
    uint32_t generation, uint32_t free_heap, size_t portal_asset_bytes,
    const char *ota_slot, const char *ota_state, bool ota_rollback_possible,
    const ykv_provision_memory_diag_t *memory)
{
    if (output == NULL || output_size == 0U) return false;
    char version[128];
    char ip[64];
    char state[48];
    char error[96];
    char slot[32];
    char ota[32];
    if (!ykv_json_escape(firmware_version != NULL ? firmware_version : "", version, sizeof(version)) ||
        !ykv_json_escape(ip_address != NULL ? ip_address : "", ip, sizeof(ip)) ||
        !ykv_json_escape(join_state != NULL ? join_state : "idle", state, sizeof(state)) ||
        !ykv_json_escape(last_error != NULL ? last_error : "", error, sizeof(error)) ||
        !ykv_json_escape(ota_slot != NULL ? ota_slot : "none", slot, sizeof(slot)) ||
        !ykv_json_escape(ota_state != NULL ? ota_state : "undefined", ota, sizeof(ota))) {
        return false;
    }
    char rssi_text[24];
    if (rssi_valid) {
        (void)snprintf(rssi_text, sizeof(rssi_text), "%d", rssi);
    } else {
        memcpy(rssi_text, "null", 5U);
    }
    char memory_text[192];
    memory_text[0] = '\0';
    if (memory != NULL) {
        const int memory_written = snprintf(
            memory_text, sizeof(memory_text),
            ",\"memory\":{\"internal_free\":%lu,\"internal_largest\":%lu,"
            "\"psram_free\":%lu,\"psram_largest\":%lu,\"total_free\":%lu}",
            (unsigned long)memory->internal_free,
            (unsigned long)memory->internal_largest,
            (unsigned long)memory->psram_free,
            (unsigned long)memory->psram_largest,
            (unsigned long)memory->total_free);
        if (memory_written < 0 || (size_t)memory_written >= sizeof(memory_text)) {
            return false;
        }
    }
    const int written = snprintf(
        output, output_size,
        "{\"firmware_version\":\"%s\",\"sta_connected\":%s,\"ap_active\":%s,"
        "\"ip\":\"%s\",\"rssi\":%s,\"join_state\":\"%s\",\"last_error\":\"%s\","
        "\"generation\":%lu,\"free_heap\":%lu,\"portal_asset_bytes\":%lu,"
        "\"ota_slot\":\"%s\",\"ota_state\":\"%s\",\"rollback_possible\":%s%s}",
        version, sta_connected ? "true" : "false", ap_active ? "true" : "false",
        ip, rssi_text, state, error,
        (unsigned long)generation, (unsigned long)free_heap,
        (unsigned long)portal_asset_bytes, slot, ota,
        ota_rollback_possible ? "true" : "false", memory_text);
    return written > 0 && (size_t)written < output_size;
}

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
    const ykv_provision_airplay_diag_t *airplay)
{
    return ykv_provision_diagnostics_full_json(
        output, output_size, firmware_version, sta_connected, ap_active,
        ip_address, rssi_valid, rssi, join_state, last_error, generation,
        free_heap, portal_asset_bytes, ota_slot, ota_state,
        ota_rollback_possible, memory, airplay, NULL);
}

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
    const ykv_provision_wifi_link_diag_t *wifi_link)
{
    if (output == NULL || output_size == 0U) return false;
    char base[1280];
    if (!ykv_provision_diagnostics_json(
            base, sizeof(base), firmware_version, sta_connected, ap_active,
            ip_address, rssi_valid, rssi, join_state, last_error, generation,
            free_heap, portal_asset_bytes, ota_slot, ota_state,
            ota_rollback_possible, memory)) {
        return false;
    }
    const size_t base_len = strlen(base);
    if (base_len < 2U || base[base_len - 1U] != '}') return false;
    /* Append optional objects before the closing brace of the base object. */
    size_t used = base_len - 1U;
    bool wrote_object = false;
    if (output_size <= used + 2U) return false;
    memcpy(output, base, used);
    output[used] = '\0';
    if (airplay != NULL) {
        char receiver[96];
        char media[96];
        char code[160];
        char detail[1024];
        char device[128];
        char device_id[64];
        if (!ykv_json_escape(airplay->device_id != NULL ? airplay->device_id : "",
                             device_id, sizeof(device_id)) ||
            !ykv_json_escape(airplay->receiver_state != NULL ? airplay->receiver_state : "IDLE",
                             receiver, sizeof(receiver)) ||
            !ykv_json_escape(airplay->media_state != NULL ? airplay->media_state : "IDLE",
                             media, sizeof(media)) ||
            !ykv_json_escape(airplay->error_code != NULL ? airplay->error_code : "",
                             code, sizeof(code)) ||
            !ykv_json_escape(airplay->error_detail != NULL ? airplay->error_detail : "",
                             detail, sizeof(detail)) ||
            !ykv_json_escape(airplay->device_name != NULL ? airplay->device_name : "",
                             device, sizeof(device))) {
            return false;
        }
        const int written = snprintf(
            output + used, output_size - used,
            ",\"airplay\":{\"receiver_state\":\"%s\",\"media_state\":\"%s\","
            "\"error_code\":\"%s\",\"error_detail\":\"%s\",\"device_name\":\"%s\","
            "\"device_id\":\"%s\","
            "\"tcp_ready\":%s,\"active\":%s,\"parked\":%s,\"encrypted\":%s,"
            "\"connections\":%u}",
            receiver, media, code, detail, device, device_id,
            airplay->tcp_ready ? "true" : "false",
            airplay->active ? "true" : "false",
            airplay->parked ? "true" : "false",
            airplay->encrypted ? "true" : "false",
            (unsigned)airplay->connections);
        if (written <= 0 || (size_t)written >= output_size - used) return false;
        used += (size_t)written;
        wrote_object = true;
    }
    if (wifi_link != NULL) {
        char bssid[32];
        char phy[32];
        int link_channel = wifi_link->valid ? wifi_link->channel : 0;
        int link_rssi = wifi_link->valid ? wifi_link->rssi : 0;
        int link_bandwidth = wifi_link->valid ? wifi_link->bandwidth_mhz : 0;
        int link_aid = wifi_link->valid ? wifi_link->aid : 0;
        if (!ykv_json_escape(wifi_link->valid && wifi_link->bssid != NULL
                                 ? wifi_link->bssid : "",
                             bssid, sizeof(bssid)) ||
            !ykv_json_escape(wifi_link->valid && wifi_link->phy != NULL
                                 ? wifi_link->phy : "",
                             phy, sizeof(phy))) {
            return false;
        }
        const int written = snprintf(
            output + used, output_size - used,
            ",\"wifi_link\":{\"valid\":%s,\"bssid\":\"%s\",\"channel\":%d,"
            "\"rssi\":%d,\"phy\":\"%s\",\"bandwidth_mhz\":%d,\"aid\":%d,"
            "\"connects\":%u,\"disconnects\":%u,\"beacon_timeouts\":%u,"
            "\"last_disconnect_reason\":%u}",
            wifi_link->valid ? "true" : "false", bssid, link_channel,
            link_rssi, phy, link_bandwidth, link_aid,
            wifi_link->connects, wifi_link->disconnects,
            wifi_link->beacon_timeouts,
            wifi_link->last_disconnect_reason);
        if (written <= 0 || (size_t)written >= output_size - used) return false;
        used += (size_t)written;
        wrote_object = true;
    }
    (void)wrote_object;
    if (used + 2U > output_size) return false;
    output[used++] = '}';
    output[used] = '\0';
    return true;
}

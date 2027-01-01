/* Host-unit tests for pure provisioning helpers: captive probe classification,
 * DNS response builder, scan/diagnostics JSON and portal static asset hygiene.
 * These are not NETWORK-HIL captive-portal or device acceptance evidence. */
#include "provisioning.h"
#include "unity.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef YKV_PORTAL_HTML
#error "YKV_PORTAL_HTML must point at firmware/main/portal.html"
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_captive_probe_paths_and_redirect(void)
{
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/generate_204"));
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/generate_204?x=1"));
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/hotspot-detect.html"));
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/connecttest.txt"));
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/ncsi.txt"));
    TEST_ASSERT_TRUE(ykv_captive_probe_path("/fwlink"));
    TEST_ASSERT_FALSE(ykv_captive_probe_path("/"));
    TEST_ASSERT_FALSE(ykv_captive_probe_path("/api/config"));
    TEST_ASSERT_FALSE(ykv_captive_probe_path(NULL));
    TEST_ASSERT_EQUAL_STRING("http://192.168.4.1/", ykv_captive_redirect_url());
}

static size_t build_query(uint8_t *out, const char *name, uint16_t qtype)
{
    memset(out, 0, 12);
    out[0] = 0x12U;
    out[1] = 0x34U;
    out[2] = 0x01U; /* RD */
    out[5] = 1U;    /* QDCOUNT */
    size_t at = 12U;
    const char *part = name;
    while (*part != '\0') {
        const char *dot = strchr(part, '.');
        const size_t length = dot != NULL ? (size_t)(dot - part) : strlen(part);
        out[at++] = (uint8_t)length;
        memcpy(out + at, part, length);
        at += length;
        if (dot == NULL) break;
        part = dot + 1;
    }
    out[at++] = 0U;
    out[at++] = (uint8_t)(qtype >> 8);
    out[at++] = (uint8_t)(qtype & 0xffU);
    out[at++] = 0U;
    out[at++] = 1U;
    return at;
}

static void test_dns_build_response(void)
{
    uint8_t query[128];
    uint8_t response[256];
    const size_t query_len = build_query(query, "connectivitycheck.gstatic.com", 1U);
    const uint8_t ip[4] = {192U, 168U, 4U, 1U};
    const size_t reply = ykv_dns_build_response(query, query_len, ip, response, sizeof(response));
    TEST_ASSERT_EQUAL_UINT32(query_len + 16U, reply);
    TEST_ASSERT_EQUAL_UINT8(0x12U, response[0]);
    TEST_ASSERT_EQUAL_UINT8(0x34U, response[1]);
    TEST_ASSERT_EQUAL_UINT8(0x81U, response[2]);
    TEST_ASSERT_EQUAL_UINT8(0x80U, response[3]);
    TEST_ASSERT_EQUAL_UINT8(0U, response[4]);
    TEST_ASSERT_EQUAL_UINT8(1U, response[5]); /* QDCOUNT */
    TEST_ASSERT_EQUAL_UINT8(0U, response[6]);
    TEST_ASSERT_EQUAL_UINT8(1U, response[7]); /* ANCOUNT */
    const uint8_t *answer = response + query_len;
    TEST_ASSERT_EQUAL_UINT8(0xc0U, answer[0]);
    TEST_ASSERT_EQUAL_UINT8(0x0cU, answer[1]);
    TEST_ASSERT_EQUAL_UINT8(1U, answer[3]); /* A */
    TEST_ASSERT_EQUAL_UINT8(4U, answer[11]);
    TEST_ASSERT_EQUAL_UINT8(192U, answer[12]);
    TEST_ASSERT_EQUAL_UINT8(168U, answer[13]);
    TEST_ASSERT_EQUAL_UINT8(4U, answer[14]);
    TEST_ASSERT_EQUAL_UINT8(1U, answer[15]);

    /* AAAA query gets a NOERROR/NODATA reply (no synthetic AAAA answer). */
    const size_t aaaa_len = build_query(query, "example.com", 28U);
    TEST_ASSERT_EQUAL_UINT32(aaaa_len,
        ykv_dns_build_response(query, aaaa_len, ip, response, sizeof(response)));
    TEST_ASSERT_EQUAL_UINT8(0x81U, response[2]);
    TEST_ASSERT_EQUAL_UINT8(0x80U, response[3]);
    TEST_ASSERT_EQUAL_UINT8(1U, response[5]); /* QDCOUNT */
    TEST_ASSERT_EQUAL_UINT8(0U, response[7]); /* ANCOUNT */
    /* Truncated and too-small buffers are rejected. */
    const size_t a_len = build_query(query, "example.com", 1U);
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_dns_build_response(query, 5U, ip, response, sizeof(response)));
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_dns_build_response(query, a_len, ip, response, a_len + 4U));
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_dns_build_response(NULL, a_len, ip, response, sizeof(response)));
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_dns_build_response(query, a_len, NULL, response, sizeof(response)));
    TEST_ASSERT_EQUAL_UINT32(0U, ykv_dns_build_response(query, a_len, ip, NULL, sizeof(response)));
}

static void test_scan_and_diagnostics_json(void)
{
    char escaped[64];
    TEST_ASSERT_TRUE(ykv_json_escape("a\"b\\c\n", escaped, sizeof(escaped)));
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\u000a", escaped);
    char tiny[4];
    TEST_ASSERT_FALSE(ykv_json_escape("abcdef", tiny, sizeof(tiny)));

    ykv_wifi_scan_entry_t entries[2];
    memset(entries, 0, sizeof(entries));
    strcpy(entries[0].ssid, "home \"5\"");
    entries[0].rssi = -42;
    entries[0].secure = true;
    strcpy(entries[1].ssid, "cafe");
    entries[1].rssi = -71;
    entries[1].secure = false;
    char json[1024];
    TEST_ASSERT_TRUE(ykv_provision_scan_json(entries, 2U, json, sizeof(json)));
    TEST_ASSERT_EQUAL_STRING(
        "{\"networks\":[{\"ssid\":\"home \\\"5\\\"\",\"rssi\":-42,\"secure\":true},"
        "{\"ssid\":\"cafe\",\"rssi\":-71,\"secure\":false}]}", json);
    TEST_ASSERT_FALSE(ykv_provision_scan_json(entries, 2U, json, 16U));
    TEST_ASSERT_FALSE(ykv_provision_scan_json(NULL, 1U, json, sizeof(json)));
    TEST_ASSERT_FALSE(ykv_provision_scan_json(entries, YKV_PROVISION_SCAN_MAX + 1U,
                                              json, sizeof(json)));

    char diag[512];
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_json(
        diag, sizeof(diag), "1.2.3", false, true, "", false, 0,
        "failed", "auth_failed", 7U, 123456U, 4096U,
        "ota_1", "pending_verify", true, NULL));
    TEST_ASSERT_NULL(strstr(diag, "\"memory\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"firmware_version\":\"1.2.3\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"sta_connected\":false"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ap_active\":true"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"rssi\":null"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"join_state\":\"failed\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"last_error\":\"auth_failed\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"generation\":7"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"portal_asset_bytes\":4096"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ota_slot\":\"ota_1\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ota_state\":\"pending_verify\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"rollback_possible\":true"));
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_json(
        diag, sizeof(diag), "1.2.3", true, false, "192.168.1.50", true, -55,
        "connected", "", 8U, 1000U, 4096U,
        "ota_0", "valid", false, NULL));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ip\":\"192.168.1.50\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"rssi\":-55"));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"join_state\":\"connected\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"last_error\":\"\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ota_slot\":\"ota_0\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"ota_state\":\"valid\""));
    TEST_ASSERT_NOT_NULL(strstr(diag, "\"rollback_possible\":false"));
    ykv_provision_airplay_diag_t airplay_diag;
    memset(&airplay_diag, 0, sizeof(airplay_diag));
    airplay_diag.receiver_state = "PLAYING";
    airplay_diag.media_state = "PLAYING";
    airplay_diag.error_code = "unsupported_pairing";
    airplay_diag.error_detail = "AirPlay 2 pair \"setup\"";
    airplay_diag.device_name = "Salon";
    airplay_diag.device_id = "AABBCCDDEEFF";
    airplay_diag.tcp_ready = true;
    airplay_diag.active = true;
    airplay_diag.parked = false;
    airplay_diag.encrypted = true;
    airplay_diag.connections = 2U;
    char adiag[4096];
    const ykv_provision_memory_diag_t memory_diag = {
        .internal_free = 12345U,
        .internal_largest = 6789U,
        .psram_free = 7654321U,
        .psram_largest = 6543210U,
        .total_free = 7666666U,
    };
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_airplay_json(
        adiag, sizeof(adiag), "1.2.3", true, false, "192.168.1.50", true, -55,
        "connected", "", 8U, 1000U, 4096U, "ota_0", "valid", false,
        &memory_diag, &airplay_diag));
    TEST_ASSERT_NOT_NULL(strstr(adiag,
        "\"memory\":{\"internal_free\":12345,\"internal_largest\":6789,"
        "\"psram_free\":7654321,\"psram_largest\":6543210,\"total_free\":7666666}"));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"airplay\":{\"receiver_state\":\"PLAYING\""));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"error_code\":\"unsupported_pairing\""));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"error_detail\":\"AirPlay 2 pair \\\"setup\\\"\""));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"device_id\":\"AABBCCDDEEFF\""));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"tcp_ready\":true"));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"active\":true"));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"parked\":false"));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"encrypted\":true"));
    TEST_ASSERT_NOT_NULL(strstr(adiag, "\"connections\":2"));
    /* A NULL AirPlay diagnostic keeps the base JSON without AirPlay keys. */
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_airplay_json(
        adiag, sizeof(adiag), "1.2.3", true, false, "192.168.1.50", true, -55,
        "connected", "", 8U, 1000U, 4096U, "ota_0", "valid", false, NULL, NULL));
    TEST_ASSERT_NULL(strstr(adiag, "\"airplay\""));
    TEST_ASSERT_NULL(strstr(adiag, "\"memory\""));

    /* Full JSON appends the connected-AP link object after AirPlay. */
    ykv_provision_wifi_link_diag_t link_diag;
    memset(&link_diag, 0, sizeof(link_diag));
    link_diag.valid = true;
    link_diag.bssid = "aa:bb:cc:dd:ee:ff";
    link_diag.channel = 36;
    link_diag.rssi = -41;
    link_diag.phy = "vht20";
    link_diag.bandwidth_mhz = 20;
    link_diag.aid = 7;
    link_diag.connects = 3U;
    link_diag.disconnects = 2U;
    link_diag.beacon_timeouts = 1U;
    link_diag.last_disconnect_reason = 200U;
    char fdiag[4096];
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_full_json(
        fdiag, sizeof(fdiag), "1.2.3", true, false, "192.168.1.50", true, -41,
        "connected", "", 8U, 1000U, 4096U, "ota_0", "valid", false,
        &memory_diag, &airplay_diag, &link_diag));
    TEST_ASSERT_NOT_NULL(strstr(fdiag,
        "\"wifi_link\":{\"valid\":true,\"bssid\":\"aa:bb:cc:dd:ee:ff\","
        "\"channel\":36,\"rssi\":-41,\"phy\":\"vht20\",\"bandwidth_mhz\":20,"
        "\"aid\":7,\"connects\":3,\"disconnects\":2,\"beacon_timeouts\":1,"
        "\"last_disconnect_reason\":200}"));
    TEST_ASSERT_NOT_NULL(strstr(fdiag, "\"airplay\":{\"receiver_state\":\"PLAYING\""));
    TEST_ASSERT_EQUAL_CHAR('}', fdiag[strlen(fdiag) - 1U]);
    /* A disconnected link object reports its session counters with valid=false. */
    ykv_provision_wifi_link_diag_t down_diag;
    memset(&down_diag, 0, sizeof(down_diag));
    down_diag.disconnects = 4U;
    down_diag.last_disconnect_reason = 201U;
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_full_json(
        fdiag, sizeof(fdiag), "1.2.3", false, false, "", false, 0,
        "failed", "disconnected", 8U, 1000U, 4096U, "ota_0", "valid", false,
        NULL, NULL, &down_diag));
    TEST_ASSERT_NOT_NULL(strstr(fdiag,
        "\"wifi_link\":{\"valid\":false,\"bssid\":\"\",\"channel\":0,"
        "\"rssi\":0,\"phy\":\"\",\"bandwidth_mhz\":0,\"aid\":0,"
        "\"connects\":0,\"disconnects\":4,\"beacon_timeouts\":0,"
        "\"last_disconnect_reason\":201}"));
    TEST_ASSERT_NULL(strstr(fdiag, "\"airplay\""));
    /* A NULL link argument omits the object entirely. */
    TEST_ASSERT_TRUE(ykv_provision_diagnostics_full_json(
        fdiag, sizeof(fdiag), "1.2.3", true, false, "192.168.1.50", true, -55,
        "connected", "", 8U, 1000U, 4096U, "ota_0", "valid", false,
        NULL, &airplay_diag, NULL));
    TEST_ASSERT_NULL(strstr(fdiag, "\"wifi_link\""));
    TEST_ASSERT_NOT_NULL(strstr(fdiag, "\"airplay\""));
    /* Too small an output buffer fails instead of truncating the JSON. */
    TEST_ASSERT_FALSE(ykv_provision_diagnostics_full_json(
        fdiag, 64U, "1.2.3", true, false, "192.168.1.50", true, -41,
        "connected", "", 8U, 1000U, 4096U, "ota_0", "valid", false,
        &memory_diag, &airplay_diag, &link_diag));
}

static void test_portal_html_has_no_external_assets(void)
{
    FILE *file = fopen(YKV_PORTAL_HTML, "rb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_INT(0, fseek(file, 0, SEEK_END));
    const long size = ftell(file);
    TEST_ASSERT_TRUE(size > 0L);
    TEST_ASSERT_EQUAL_INT(0, fseek(file, 0, SEEK_SET));
    char *html = (char *)malloc((size_t)size + 1U);
    TEST_ASSERT_NOT_NULL(html);
    const size_t read = fread(html, 1U, (size_t)size, file);
    fclose(file);
    html[read] = '\0';
    TEST_ASSERT_EQUAL_UINT32((uint32_t)size, (uint32_t)read);
    TEST_ASSERT_NULL(strstr(html, "<link"));
    TEST_ASSERT_NULL(strstr(html, "<script src"));
    TEST_ASSERT_NULL(strstr(html, "@import"));
    TEST_ASSERT_NULL(strstr(html, "url("));
    TEST_ASSERT_NULL(strstr(html, "src=\"http"));
    TEST_ASSERT_NULL(strstr(html, "href=\"http"));
    /* No portal control is required and the main form does not run mandatory
     * browser validation; empty or partial values are judged by the backend. */
    TEST_ASSERT_NULL(strstr(html, "required"));
    TEST_ASSERT_NULL(strstr(html, "reportValidity"));
    TEST_ASSERT_NOT_NULL(strstr(html, "<form id=\"settings\" novalidate>"));
    /* HTTP URLs are always accepted; the obsolete insecure-HTTP checkbox and
     * its submitted flag are gone from the portal while schema/NVS keeps the
     * legacy field for existing records. */
    TEST_ASSERT_NULL(strstr(html, "id=\"insecure\""));
    TEST_ASSERT_NULL(strstr(html, "allow_insecure_http"));
    /* LLM test panel markup and separate response element must stay inline. */
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"llm-test\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"llm-system\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"llm-input\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"tts-input\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "system_prompt"));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"llm-response\""));
    /* System/user/TTS text controls have no arbitrary maxlength cap, and the
     * removed character cap controls are gone. */
    static const char *const text_ids[] = {
        "id=\"llm-system\"", "id=\"llm-input\"", "id=\"tts-input\"",
    };
    for (size_t i = 0U; i < sizeof(text_ids) / sizeof(text_ids[0]); ++i) {
        const char *hit = strstr(html, text_ids[i]);
        TEST_ASSERT_NOT_NULL(hit);
        if (hit == NULL) continue;
        /* Find the opening tag for this id and check it has no maxlength. */
        const char *tag_start = hit;
        while (tag_start > html && tag_start[-1] != '<') --tag_start;
        const char *tag_end = strchr(hit, '>');
        TEST_ASSERT_NOT_NULL(tag_end);
        if (tag_end == NULL) continue;
        const size_t tag_length = (size_t)(tag_end - tag_start) + 1U;
        char *tag = (char *)malloc(tag_length + 1U);
        TEST_ASSERT_NOT_NULL(tag);
        if (tag != NULL) {
            memcpy(tag, tag_start, tag_length);
            tag[tag_length] = '\0';
            TEST_ASSERT_NULL(strstr(tag, "maxlength"));
            free(tag);
        }
    }
    /* The default user prompt is real UTF-8 "Merhaba, kendini kısaca tanıt." */
    const char *input = strstr(html, "id=\"llm-input\"");
    TEST_ASSERT_NOT_NULL(input);
    if (input != NULL) {
        TEST_ASSERT_NOT_NULL(strstr(input, "Merhaba, kendini k\u0131saca tan\u0131t."));
    }
    TEST_ASSERT_NULL(strstr(html, "id=\"lmax\""));
    TEST_ASSERT_NULL(strstr(html, "id=\"tmax\""));
    TEST_ASSERT_NULL(strstr(html, "Azami yan\u0131t karakteri"));
    TEST_ASSERT_NULL(strstr(html, "Azami metin karakteri"));
    TEST_ASSERT_NOT_NULL(strstr(html, "Sistem istemi (system rol\u00fc; bo\u015fsa g\u00f6nderilmez)"));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/llm-test/config"));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/llm-test/request"));
    /* TTS test panel streams WAV to a playable audio control. */
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"tts-test\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"tts-audio\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/tts-test/config"));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/tts-test/request"));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"tts-from-llm\""));
    /* Service settings live permanently inside their matching test panels:
     * STT fields in #stt-test, LLM fields in #llm-test and TTS fields in
     * #tts-test. No combined service heading/fieldset and no duplicated service
     * field may exist anywhere. */
    TEST_ASSERT_NOT_NULL(strstr(html, "[hidden]{display:none}"));
    TEST_ASSERT_NULL(strstr(html, "id=\"services\""));
    TEST_ASSERT_NULL(strstr(html, "Hizmet ayarlar\u0131"));
    TEST_ASSERT_NULL(strstr(html, "service-settings"));
    TEST_ASSERT_NULL(strstr(html, "$('services').hidden=!enabled;"));
    TEST_ASSERT_NULL(strstr(html, "$('services').disabled=!enabled;"));
    static const char *const service_panels[3] = {
        "<fieldset id=\"stt-test\" hidden disabled><legend>STT test paneli (OpenAI uyumlu /v1)</legend>",
        "<fieldset id=\"llm-test\" hidden disabled><legend>LLM test paneli (OpenAI uyumlu /v1)</legend>",
        "<fieldset id=\"tts-test\" hidden disabled><legend>TTS test paneli (OpenAI uyumlu /v1)</legend>",
    };
    static const char *const service_panel_ids[3] = {
        "id=\"stt-test\"", "id=\"llm-test\"", "id=\"tts-test\"",
    };
    const char *save = strstr(html, "<button type=\"submit\" id=\"save\">");
    TEST_ASSERT_NOT_NULL(save);
    const char *panel_start[3] = {NULL, NULL, NULL};
    const char *panel_end[3] = {NULL, NULL, NULL};
    for (size_t i = 0U; i < 3U; ++i) {
        panel_start[i] = strstr(html, service_panels[i]);
        TEST_ASSERT_NOT_NULL(panel_start[i]);
        if (panel_start[i] != NULL) {
            TEST_ASSERT_NULL(strstr(panel_start[i] + 1U, service_panels[i]));
            panel_end[i] = strstr(panel_start[i], "</fieldset>");
            TEST_ASSERT_NOT_NULL(panel_end[i]);
        }
        /* Each panel id appears exactly once. */
        const char *first_id = strstr(html, service_panel_ids[i]);
        TEST_ASSERT_NOT_NULL(first_id);
        if (first_id != NULL) {
            TEST_ASSERT_NULL(strstr(first_id + strlen(service_panel_ids[i]),
                                    service_panel_ids[i]));
        }
    }
    static const char *const stt_fields[] = {
        "id=\"surl\"", "id=\"smodel\"", "id=\"sauth\"", "id=\"sconfigured\"",
        "id=\"slang\"", "id=\"stimeout\"",
    };
    static const char *const llm_fields[] = {
        "id=\"lurl\"", "id=\"lmodel\"", "id=\"lauth\"", "id=\"lconfigured\"",
        "id=\"ltimeout\"",
    };
    static const char *const tts_fields[] = {
        "id=\"turl\"", "id=\"tmodel\"", "id=\"tauth\"", "id=\"tconfigured\"",
        "id=\"voice\"", "id=\"ttimeout\"", "id=\"speed\"", "id=\"ttsgain\"",
    };
    const char *const *groups[3] = {stt_fields, llm_fields, tts_fields};
    const size_t group_sizes[3] = {
        sizeof(stt_fields) / sizeof(stt_fields[0]),
        sizeof(llm_fields) / sizeof(llm_fields[0]),
        sizeof(tts_fields) / sizeof(tts_fields[0]),
    };
    for (size_t g = 0U; g < 3U; ++g) {
        if (panel_start[g] == NULL || panel_end[g] == NULL) continue;
        for (size_t i = 0U; i < group_sizes[g]; ++i) {
            const char *hit = strstr(panel_start[g], groups[g][i]);
            TEST_ASSERT_NOT_NULL(hit);
            if (hit != NULL) {
                TEST_ASSERT_TRUE(hit < panel_end[g]);
                TEST_ASSERT_NULL(strstr(hit + 1U, groups[g][i]));
            }
            const char *first = strstr(html, groups[g][i]);
            TEST_ASSERT_NOT_NULL(first);
            if (first != NULL) {
                TEST_ASSERT_NULL(strstr(first + strlen(groups[g][i]), groups[g][i]));
            }
            for (size_t other = 0U; other < 3U; ++other) {
                if (other == g) continue;
                if (panel_start[other] != NULL && panel_end[other] != NULL) {
                    TEST_ASSERT_TRUE(hit == NULL || hit < panel_start[other] ||
                                     hit > panel_end[other]);
                }
            }
        }
    }
    /* Each test panel has exactly one base-URL label/control and one model
     * label/control. The old duplicate test-only endpoint controls are gone
     * and the settings-backed fields are the single source in each panel. */
    TEST_ASSERT_NULL(strstr(html, "Temel URL (/v1 ile bitmeli)"));
    static const char *const duplicate_controls[] = {
        "id=\"llm-url\"", "id=\"llm-model\"", "id=\"llm-timeout\"",
        "id=\"tts-url\"", "id=\"tts-model\"", "id=\"tts-voice\"",
        "id=\"tts-timeout\"",
        "id=\"stt-url\"", "id=\"stt-model\"", "id=\"stt-language\"",
        "id=\"stt-timeout\"",
    };
    for (size_t i = 0U; i < sizeof(duplicate_controls) / sizeof(duplicate_controls[0]); ++i) {
        TEST_ASSERT_NULL(strstr(html, duplicate_controls[i]));
    }
    TEST_ASSERT_NULL(strstr(html, "1\u2026600 s"));
    static const char *const url_label = "Temel URL";
    static const char *const model_label = ">Model</label>";
    static const char *const timeout_label = "Zaman a\u015f\u0131m\u0131";
    static const char *const language_label = ">Dil</label>";
    static const char *const voice_label = "Ses kimli\u011fi";
    static const char *const panel_single_labels[3][2] = {
        {timeout_label, language_label},
        {timeout_label, NULL},
        {timeout_label, voice_label},
    };
    for (size_t g = 0U; g < 3U; ++g) {
        if (panel_start[g] == NULL || panel_end[g] == NULL) continue;
        const char *labels[3] = {url_label, model_label,
                                 panel_single_labels[g][0]};
        for (size_t l = 0U; l < 3U; ++l) {
            if (labels[l] == NULL) continue;
            size_t count = 0U;
            for (const char *p = strstr(panel_start[g], labels[l]);
                 p != NULL && p < panel_end[g];
                 p = strstr(p + strlen(labels[l]), labels[l])) {
                ++count;
            }
            TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)count);
        }
        if (panel_single_labels[g][1] != NULL) {
            size_t count = 0U;
            for (const char *p = strstr(panel_start[g], panel_single_labels[g][1]);
                 p != NULL && p < panel_end[g];
                 p = strstr(p + strlen(panel_single_labels[g][1]),
                            panel_single_labels[g][1])) {
                ++count;
            }
            TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)count);
        }
    }
    /* Retained timeout/voice/language controls are the ones the panel
     * loaders and save handlers read; no removed test-only id survives. */
    static const char *const retained_scripts[] = {
        "$('ltimeout').value", "$('ttimeout').value", "$('stimeout').value",
        "$('slang').value", "$('voice').value",
    };
    for (size_t i = 0U; i < sizeof(retained_scripts) / sizeof(retained_scripts[0]); ++i) {
        TEST_ASSERT_NOT_NULL(strstr(html, retained_scripts[i]));
    }
    TEST_ASSERT_NOT_NULL(strstr(html, "timeout_s:Number($('ltimeout').value)"));
    TEST_ASSERT_NOT_NULL(strstr(html, "timeout_s:Number($('ttimeout').value)"));
    TEST_ASSERT_NOT_NULL(strstr(html, "timeout_s:Number($('stimeout').value)"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "playback_gain_percent:Number($('ttsgain').value)"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "$('ttsgain').value=String(Number((stored&&c.playback_gain_percent)||100));"));
    /* Timeout inputs stay numeric but carry no min/max attributes, and the
     * panel loaders do not clamp stored values to a 1..120 s range. */
    static const char *const timeout_input_ids[] = {
        "id=\"ltimeout\"", "id=\"ttimeout\"", "id=\"stimeout\"",
    };
    for (size_t i = 0U; i < sizeof(timeout_input_ids) / sizeof(timeout_input_ids[0]); ++i) {
        const char *hit = strstr(html, timeout_input_ids[i]);
        TEST_ASSERT_NOT_NULL(hit);
        if (hit == NULL) continue;
        const char *tag_start = hit;
        while (tag_start > html && tag_start[-1] != '<') --tag_start;
        const char *tag_end = strchr(hit, '>');
        TEST_ASSERT_NOT_NULL(tag_end);
        if (tag_end == NULL) continue;
        const size_t tag_length = (size_t)(tag_end - tag_start) + 1U;
        char *tag = (char *)malloc(tag_length + 1U);
        TEST_ASSERT_NOT_NULL(tag);
        if (tag != NULL) {
            memcpy(tag, tag_start, tag_length);
            tag[tag_length] = '\0';
            TEST_ASSERT_NOT_NULL(strstr(tag, "type=\"number\""));
            TEST_ASSERT_NULL(strstr(tag, "min="));
            TEST_ASSERT_NULL(strstr(tag, "max="));
            free(tag);
        }
    }
    TEST_ASSERT_NULL(strstr(html, "Math.min(120,Math.max(1"));
    TEST_ASSERT_NOT_NULL(strstr(html, "Zaman a\u015f\u0131m\u0131 (s)"));
    /* Each panel keeps one dedicated Authorization label/control and no
     * custom-header default duplicates it; Authorization is rejected in the
     * custom-header rows and retained only when the test record already has
     * it. A panel checkbox reflects the test record, not main appcfg. */
    static const char *const auth_label = "Tam Authorization ba\u015fl\u0131k sat\u0131r\u0131";
    static const char *const auth_ids[3][2] = {
        {"id=\"sauth\"", "id=\"sconfigured\""},
        {"id=\"lauth\"", "id=\"lconfigured\""},
        {"id=\"tauth\"", "id=\"tconfigured\""},
    };
    for (size_t g = 0U; g < 3U; ++g) {
        if (panel_start[g] == NULL || panel_end[g] == NULL) continue;
        size_t auth_labels = 0U;
        for (const char *p = strstr(panel_start[g], auth_label);
             p != NULL && p < panel_end[g];
             p = strstr(p + strlen(auth_label), auth_label)) {
            ++auth_labels;
        }
        TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)auth_labels);
        for (size_t i = 0U; i < 2U; ++i) {
            const char *hit = strstr(panel_start[g], auth_ids[g][i]);
            TEST_ASSERT_NOT_NULL(hit);
            if (hit != NULL) {
                TEST_ASSERT_TRUE(hit < panel_end[g]);
                TEST_ASSERT_NULL(strstr(hit + 1U, auth_ids[g][i]));
            }
        }
    }
    TEST_ASSERT_NULL(strstr(html, "headerRow(box,'Authorization',false)"));
    TEST_ASSERT_NULL(strstr(html, "appAuthConfigured"));
    TEST_ASSERT_NOT_NULL(strstr(html, "Ba\u015fl\u0131k ad\u0131 (\u00f6r. X-Trace)"));
    TEST_ASSERT_NOT_NULL(strstr(html, "isAuthorizationName(name)"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "Authorization yaln\u0131zca kendi alan\u0131ndan girilir"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "Authorization sat\u0131r\u0131 \"Authorization: <de\u011fer>\" bi\u00e7iminde olmal\u0131d\u0131r"));
    TEST_ASSERT_NOT_NULL(strstr(html, "if(line.length>399||value.length>384)"));
    TEST_ASSERT_NOT_NULL(strstr(html, "$(configuredId).checked=parsed.auth;"));
    /* The LLM panel save handler posts only its own fields and never reads or
     * validates the Wi-Fi, STT or TTS controls. */
    const char *llm_save = strstr(html, "$('llm-save').addEventListener('click'");
    TEST_ASSERT_NOT_NULL(llm_save);
    if (llm_save != NULL) {
        const char *llm_save_end = strstr(llm_save, "$('llm-clear').addEventListener");
        TEST_ASSERT_NOT_NULL(llm_save_end);
        if (llm_save_end != NULL) {
            const char *forbidden[] = {
                "$('surl')", "$('turl')", "$('smodel')", "$('tmodel')",
                "$('slang')", "$('voice')", "$('ssid')", "$('device')",
                "$('settings')", "reportValidity",
            };
            for (size_t i = 0U; i < sizeof(forbidden) / sizeof(forbidden[0]); ++i) {
                const char *hit = strstr(llm_save, forbidden[i]);
                TEST_ASSERT_TRUE(hit == NULL || hit >= llm_save_end);
            }
            const char *post = strstr(llm_save, "'/api/llm-test/config'");
            TEST_ASSERT_NOT_NULL(post);
            TEST_ASSERT_TRUE(post != NULL && post < llm_save_end);
        }
    }
    /* Plaintext local backup/restore controls live in their own fieldset and
     * are separate from the secret-free normal config views. */
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"backup-restore\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"backup-download\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"backup-file\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"backup-restore\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"backup-status\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "fetch('/api/backup'"));
    TEST_ASSERT_NOT_NULL(strstr(html, "fetch('/api/backup/restore'"));
    TEST_ASSERT_NOT_NULL(strstr(html, "yankivo-backup.json"));
    TEST_ASSERT_NOT_NULL(strstr(html, "type=\"file\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "d\u00fcz metin"));
    TEST_ASSERT_NOT_NULL(strstr(html, "Yede\u011fi indir"));
    TEST_ASSERT_NOT_NULL(strstr(html, "Yede\u011fi geri y\u00fckle"));
    /* OTA panel is the bottom fieldset outside the settings form; the image
     * embeds the wake model so one upload updates both. */
    TEST_ASSERT_NOT_NULL(strstr(html, "<fieldset id=\"ota\"><legend>Yaz\u0131l\u0131m g\u00fcncelleme (OTA)</legend>"));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-file\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-upload\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-progress\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-status\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-slot\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"ota-next\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/ota/status"));
    TEST_ASSERT_NOT_NULL(strstr(html, "xhr.open('POST','/api/ota')"));
    TEST_ASSERT_NOT_NULL(strstr(html, "application/octet-stream"));
    TEST_ASSERT_NOT_NULL(strstr(html, "xhr.upload.onprogress"));
    const char *ota_panel = strstr(html, "<fieldset id=\"ota\">");
    const char *form_end_outer = strstr(html, "</form>");
    TEST_ASSERT_NOT_NULL(ota_panel);
    TEST_ASSERT_NOT_NULL(form_end_outer);
    TEST_ASSERT_TRUE(ota_panel != NULL && form_end_outer != NULL && ota_panel > form_end_outer);
    const char *backup_panel = strstr(html, "id=\"backup-restore\"");
    TEST_ASSERT_TRUE(ota_panel != NULL && backup_panel != NULL && ota_panel > backup_panel);
    const char *diag_panel = strstr(html, "<fieldset><legend>Cihaz tan\u0131lama</legend>");
    TEST_ASSERT_TRUE(diag_panel != NULL && ota_panel != NULL && ota_panel > diag_panel);
    /* The replaceable-secret statement is scoped to normal views only. */
    TEST_ASSERT_NOT_NULL(strstr(html,
        "normal ayar g\u00f6r\u00fcn\u00fcmlerinden geri okunmaz"));
    TEST_ASSERT_NOT_NULL(strstr(html, "else if(llmTestAuth)headers.push({name:'Authorization',value:''});"));
    TEST_ASSERT_NOT_NULL(strstr(html, "else if(ttsTestAuth)headers.push({name:'Authorization',value:''});"));
    TEST_ASSERT_NOT_NULL(strstr(html, "else if(sttTestAuth)headers.push({name:'Authorization',value:''});"));
    TEST_ASSERT_NOT_NULL(strstr(html, "if(appConfig&&appConfig.llm)service(appConfig.llm,'l');"));
    TEST_ASSERT_NOT_NULL(strstr(html, "if(appConfig&&appConfig.tts){service(appConfig.tts,'t');"));
    TEST_ASSERT_NOT_NULL(strstr(html, "if(appConfig&&appConfig.stt){service(appConfig.stt,'s');"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "Authorization reddedilir; Authorization yaln\u0131zca yukar\u0131daki alandan girilir."));
    TEST_ASSERT_NOT_NULL(strstr(html, "varsay\u0131lan 0,6 s"));
    TEST_ASSERT_NULL(strstr(html, "yakla\u015f\u0131k 1 s"));
    TEST_ASSERT_NOT_NULL(strstr(html, "\u201cAlexa\u201d"));
    TEST_ASSERT_NULL(strstr(html, "Hi, ESP"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "sttDevState==='idle'&&!sttDevTimer&&!document.hidden"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "Panel kaydet d\u00fc\u011fmeleri yaln\u0131zca ilgili test kayd\u0131n\u0131 (llmtest/ttstest/stttest) g\u00fcnceller;"));
    TEST_ASSERT_NOT_NULL(strstr(html, "appcfg"));
    /* Service fields keep submitting with the main settings form even though
     * they are now physically inside the test panels. */
    const char *settings_form = strstr(html, "<form id=\"settings\" novalidate>");
    TEST_ASSERT_NOT_NULL(settings_form);
    const char *form_end = settings_form != NULL ? strstr(settings_form, "</form>") : NULL;
    TEST_ASSERT_NOT_NULL(form_end);
    TEST_ASSERT_TRUE(save != NULL && settings_form != NULL && form_end != NULL &&
                     save > settings_form && save < form_end);
    static const char *const service_controls[] = {
        "id=\"surl\"", "id=\"smodel\"", "id=\"sauth\"", "id=\"sconfigured\"",
        "id=\"slang\"", "id=\"stimeout\"",
        "id=\"lurl\"", "id=\"lmodel\"", "id=\"lauth\"", "id=\"lconfigured\"",
        "id=\"ltimeout\"", "id=\"turl\"", "id=\"tmodel\"", "id=\"tauth\"",
        "id=\"tconfigured\"", "id=\"voice\"", "id=\"ttimeout\"", "id=\"speed\"",
        "id=\"ttsgain\"",
    };
    for (size_t i = 0U; i < sizeof(service_controls) / sizeof(service_controls[0]); ++i) {
        const char *hit = strstr(html, service_controls[i]);
        TEST_ASSERT_NOT_NULL(hit);
        if (hit == NULL) continue;
        const char *tag_start = hit;
        while (tag_start > html && tag_start[-1] != '<') --tag_start;
        const char *tag_end = strchr(hit, '>');
        TEST_ASSERT_NOT_NULL(tag_end);
        if (tag_end != NULL) {
            const size_t tag_length = (size_t)(tag_end - tag_start) + 1U;
            char *tag = (char *)malloc(tag_length + 1U);
            TEST_ASSERT_NOT_NULL(tag);
            if (tag != NULL) {
                memcpy(tag, tag_start, tag_length);
                tag[tag_length] = '\0';
                TEST_ASSERT_NOT_NULL(strstr(tag, "form=\"settings\""));
                free(tag);
            }
        }
    }
    /* The static STT upload cap field is gone; the UART log panel is off by
     * default and tails on demand. */
    TEST_ASSERT_NULL(strstr(html, "id=\"smax\""));
    TEST_ASSERT_NULL(strstr(html, "max_upload_bytes"));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"log-panel\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"airplay-panel\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"d-airplay\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"airplay-id\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "id=\"airplay-error\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "unsupported_pairing"));
    TEST_ASSERT_NULL(strstr(html, "Chromecast"));
    TEST_ASSERT_NULL(strstr(html, "_googlecast"));
    TEST_ASSERT_NULL(strstr(html, "id=\"cast-panel\""));
    TEST_ASSERT_NOT_NULL(strstr(html, "/api/logs?since="));
    TEST_ASSERT_NOT_NULL(strstr(html, "let logOpen=false"));
    TEST_ASSERT_NOT_NULL(strstr(html, "for(const id of ['llm-test','tts-test','stt-test'])"));
    TEST_ASSERT_NOT_NULL(strstr(html, "fs.hidden=!enabled;"));
    TEST_ASSERT_NOT_NULL(strstr(html, "fs.disabled=!enabled;"));
    /* A Wi-Fi-only staged record is complete=false; after STA verification the
     * service form must still become available so STT/LLM/TTS can be filled. */
    TEST_ASSERT_NOT_NULL(strstr(html, "setServices(Boolean(c.wifi_ready&&connected));"));
    TEST_ASSERT_NULL(strstr(html, "setServices(Boolean(c.complete&&connected))"));
    /* A staged Wi-Fi-only appcfg (wifi_ready=true, complete=false) exposes the
     * service panels after STA verification, but the main save must still use
     * POST /api/wifi unless every appcfg service field is ready. Otherwise
     * changing only Wi-Fi sends empty services to /api/config and fails with
     * "config: incomplete". Test-record values/checkboxes are not appcfg
     * readiness. */
    TEST_ASSERT_NOT_NULL(strstr(html, "function servicesReadyForAppcfg(){"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "const fullSave=fullMode&&(Boolean(appConfig&&appConfig.complete)||servicesReadyForAppcfg());"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "const r=await fetch(fullSave?'/api/config':'/api/wifi',"
        "{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});"));
    TEST_ASSERT_NULL(strstr(html,
        "const r=await fetch(fullMode?'/api/config':'/api/wifi',"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "auth('sauth',appConfig.stt&&appConfig.stt.headers_configured)&&"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "auth('lauth',appConfig.llm&&appConfig.llm.headers_configured)&&"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "auth('tauth',appConfig.tts&&appConfig.tts.headers_configured);"));
    TEST_ASSERT_NOT_NULL(strstr(html,
        "const stagedWifiOnly=!fullSave&&fullMode&&appConfig&&!appConfig.complete;"));
    const char *stt_id = strstr(html, "id=\"stt-test\"");
    TEST_ASSERT_NOT_NULL(stt_id);
    const char *stt_test = strstr(html, "<fieldset id=\"stt-test\" hidden disabled><legend>STT test paneli");
    TEST_ASSERT_NOT_NULL(stt_test);
    if (stt_test != NULL && stt_id != NULL) {
        TEST_ASSERT_TRUE(save != NULL && save < stt_test);
        TEST_ASSERT_TRUE(stt_id > stt_test);
        TEST_ASSERT_NULL(strstr(stt_id + strlen("id=\"stt-test\""), "id=\"stt-test\""));
        const char *stt_ids[] = {"id=\"slang\"", "id=\"stimeout\"",
                                 "id=\"stt-silence\""};
        for (size_t i = 0U; i < sizeof(stt_ids) / sizeof(stt_ids[0]); ++i) {
            const char *hit = strstr(html, stt_ids[i]);
            TEST_ASSERT_NOT_NULL(hit);
            if (hit != NULL) {
                TEST_ASSERT_TRUE(hit > stt_test);
                const char *first = strstr(html, stt_ids[i]);
                TEST_ASSERT_NOT_NULL(first);
                if (first != NULL) {
                    TEST_ASSERT_NULL(strstr(first + strlen(stt_ids[i]), stt_ids[i]));
                }
            }
        }
    }
    printf("Portal embedded asset size: %ld bytes\n", size);
    free(html);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_captive_probe_paths_and_redirect);
    RUN_TEST(test_dns_build_response);
    RUN_TEST(test_scan_and_diagnostics_json);
    RUN_TEST(test_portal_html_has_no_external_assets);
    puts("HOST-UNIT provisioning only: no captive portal or device acceptance claim");
    return UNITY_END();
}

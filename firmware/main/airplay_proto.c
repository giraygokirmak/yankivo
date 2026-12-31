#include "airplay_proto.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int b64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int airplay_b64_decode(const char *input, size_t input_len, uint8_t *out,
                       size_t out_capacity)
{
    if (input == NULL || out == NULL) return -1;
    size_t used = 0U;
    uint32_t acc = 0U;
    unsigned bits = 0U;
    for (size_t i = 0U; i < input_len; ++i) {
        const unsigned char c = (unsigned char)input[i];
        if (c == '=' || isspace(c)) continue;
        const int v = b64_value(c);
        if (v < 0) return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6U;
        if (bits >= 8U) {
            bits -= 8U;
            if (used >= out_capacity) return -1;
            out[used++] = (uint8_t)((acc >> bits) & 0xffU);
        }
    }
    return (int)used;
}

size_t airplay_b64_encode(const uint8_t *input, size_t input_len, char *out,
                          size_t out_capacity)
{
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (out == NULL || out_capacity == 0U) return 0U;
    size_t o = 0U;
    size_t i = 0U;
    while (i + 3U <= input_len) {
        const uint32_t v = ((uint32_t)input[i] << 16) |
                           ((uint32_t)input[i + 1U] << 8) | input[i + 2U];
        if (o + 4U >= out_capacity) return 0U;
        out[o++] = table[(v >> 18) & 63U];
        out[o++] = table[(v >> 12) & 63U];
        out[o++] = table[(v >> 6) & 63U];
        out[o++] = table[v & 63U];
        i += 3U;
    }
    const size_t rem = input_len - i;
    if (rem == 1U) {
        const uint32_t v = (uint32_t)input[i] << 16;
        if (o + 4U >= out_capacity) return 0U;
        out[o++] = table[(v >> 18) & 63U];
        out[o++] = table[(v >> 12) & 63U];
        out[o++] = '=';
        out[o++] = '=';
    } else if (rem == 2U) {
        const uint32_t v = ((uint32_t)input[i] << 16) |
                           ((uint32_t)input[i + 1U] << 8);
        if (o + 4U >= out_capacity) return 0U;
        out[o++] = table[(v >> 18) & 63U];
        out[o++] = table[(v >> 12) & 63U];
        out[o++] = table[(v >> 6) & 63U];
        out[o++] = '=';
    }
    out[o] = '\0';
    return o;
}

static void trim_line(const char **start, size_t *len)
{
    while (*len > 0U && (**start == ' ' || **start == '\t')) {
        ++*start;
        --*len;
    }
    while (*len > 0U &&
           ((*start)[*len - 1U] == '\r' || (*start)[*len - 1U] == '\n' ||
            (*start)[*len - 1U] == ' ' || (*start)[*len - 1U] == '\t')) {
        --*len;
    }
}

static void parse_fmtp(const char *text, size_t len, airplay_sdp_t *out)
{
    char buf[192];
    if (len >= sizeof(buf)) len = sizeof(buf) - 1U;
    memcpy(buf, text, len);
    buf[len] = '\0';
    int count = 0;
    char *p = buf;
    while (*p != '\0' && count < 12) {
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0') break;
        char *end = p;
        long value = strtol(p, &end, 10);
        if (end == p) break;
        out->fmtp[count++] = (int)value;
        p = end;
    }
    if (count >= 8) {
        /* An fmtp line may accompany an L16 rtpmap (pyatv); sdp_parse
         * clears `alac` after the loop when `pcm_l16` was also seen. */
        out->alac = true;
        if (count >= 12) {
            out->frames_per_packet =
                out->fmtp[1] > 0 ? (uint32_t)out->fmtp[1] : 352U;
            out->bit_depth = out->fmtp[3] > 0 && out->fmtp[3] <= 32
                ? (uint8_t)out->fmtp[3] : 16U;
            out->channels = out->fmtp[7] > 0 && out->fmtp[7] <= 2
                ? (uint8_t)out->fmtp[7] : 2U;
            out->sample_rate = out->fmtp[11] > 0
                ? (uint32_t)out->fmtp[11] : 44100U;
        }
    }
}

bool airplay_sdp_parse(const char *sdp, size_t len, airplay_sdp_t *out)
{
    if (out == NULL) return false;
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 12; ++i) out->fmtp[i] = 0;
    if (sdp == NULL) return false;
    const char *p = sdp;
    const char *end = sdp + len;
    while (p < end) {
        const char *eol = p;
        while (eol < end && *eol != '\n') ++eol;
        size_t line_len = (size_t)(eol - p);
        const char *start = p;
        trim_line(&start, &line_len);
        if (line_len >= 9U && strncmp(start, "a=rtpmap:", 9U) == 0) {
            char buf[96];
            size_t n = line_len < sizeof(buf) - 1U ? line_len : sizeof(buf) - 1U;
            memcpy(buf, start, n);
            buf[n] = '\0';
            if (strstr(buf, "L16/44100/2") != NULL ||
                strstr(buf, "L16/44100/1") != NULL) {
                out->has_rtpmap = true;
                out->pcm_l16 = true;
                out->frames_per_packet = 352U;
                out->sample_rate = 44100U;
                out->channels = strstr(buf, "L16/44100/1") != NULL ? 1U : 2U;
                out->bit_depth = 16U;
            } else {
                out->has_rtpmap = true;
            }
        } else if (line_len >= 7U && strncmp(start, "a=fmtp:", 7U) == 0) {
            /* Keep the payload type as fmtp[0] (96), matching the ALAC
             * specific config token layout used by RAOP senders. */
            parse_fmtp(start + 7U, line_len - 7U, out);
        } else if (line_len >= 8U && strncmp(start, "a=aesiv:", 8U) == 0) {
            const int n = airplay_b64_decode(start + 8U, line_len - 8U,
                                             out->aesiv, 16U);
            out->has_aesiv = n == 16;
        } else if (line_len >= 13U &&
                   (strncmp(start, "a=rsa aeskey:", 13U) == 0 ||
                    strncmp(start, "a=rsaaeskey:", 12U) == 0)) {
            const char *value = start +
                (strncmp(start, "a=rsa aeskey:", 13U) == 0 ? 13U : 12U);
            const size_t value_len = line_len - (size_t)(value - start);
            if (value_len > 0U && value_len < sizeof(out->rsa_key)) {
                memcpy(out->rsa_key, value, value_len);
                out->rsa_key[value_len] = '\0';
                out->has_rsa_key = true;
            }
        }
        p = (eol < end) ? eol + 1 : end;
    }
    out->encrypted = out->has_aesiv && out->has_rsa_key;
    /* pyatv sends both L16 rtpmap and an ALAC-shaped fmtp; L16 wins. */
    if (out->pcm_l16) out->alac = false;
    out->ok = out->pcm_l16 || out->alac;
    return out->ok;
}

const char *airplay_header_get(const char *head, const char *name,
                               size_t *value_len)
{
    if (head == NULL || name == NULL) return NULL;
    const size_t name_len = strlen(name);
    const char *p = head;
    /* Skip the request/status line. */
    while (*p != '\0' && *p != '\n') ++p;
    if (*p == '\n') ++p;
    while (*p != '\0') {
        const char *eol = p;
        while (*eol != '\0' && *eol != '\n') ++eol;
        if ((size_t)(eol - p) > name_len && p[name_len] == ':' &&
            strncasecmp(p, name, name_len) == 0) {
            const char *v = p + name_len + 1;
            while (*v == ' ' || *v == '\t') ++v;
            const char *v_end = eol;
            while (v_end > v && (v_end[-1] == '\r' || v_end[-1] == ' ' ||
                                 v_end[-1] == '\t')) {
                --v_end;
            }
            if (value_len != NULL) *value_len = (size_t)(v_end - v);
            return v;
        }
        if (*eol == '\0') break;
        p = eol + 1;
    }
    return NULL;
}

bool airplay_rtp_parse(const uint8_t *pkt, size_t len, airplay_rtp_t *out)
{
    if (pkt == NULL || out == NULL || len < 12U) return false;
    memset(out, 0, sizeof(*out));
    if ((pkt[0] & 0xc0U) != 0x80U) return false;
    out->marker = (pkt[1] & 0x80U) != 0U;
    out->payload_type = pkt[1] & 0x7fU;
    out->seq = (uint16_t)(((uint16_t)pkt[2] << 8) | pkt[3]);
    out->timestamp = ((uint32_t)pkt[4] << 24) | ((uint32_t)pkt[5] << 16) |
                     ((uint32_t)pkt[6] << 8) | pkt[7];
    out->ssrc = ((uint32_t)pkt[8] << 24) | ((uint32_t)pkt[9] << 16) |
                ((uint32_t)pkt[10] << 8) | pkt[11];
    const size_t csrc_count = pkt[0] & 0x0fU;
    size_t offset = 12U + csrc_count * 4U;
    if (offset > len) return false;
    if ((pkt[0] & 0x10U) != 0U) {
        if (offset + 4U > len) return false;
        const size_t ext_words = ((size_t)pkt[offset + 2U] << 8) | pkt[offset + 3U];
        offset += 4U + ext_words * 4U;
        if (offset > len) return false;
    }
    out->packet_type = pkt[1];
    out->payload = pkt + offset;
    out->payload_len = len - offset;
    return true;
}

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static uint64_t read_be64(const uint8_t *p)
{
    return ((uint64_t)read_be32(p) << 32) | read_be32(p + 4);
}

bool airplay_control_parse_sync(const uint8_t *pkt, size_t len,
                                airplay_sync_t *out)
{
    if (pkt == NULL || out == NULL || len < 20U) return false;
    memset(out, 0, sizeof(*out));
    if (pkt[0] != 0x80U || pkt[1] != 0xd4U) return false;
    out->valid = true;
    out->flags = (uint16_t)(((uint16_t)pkt[2] << 8) | pkt[3]);
    out->rtp_timestamp_less_latency = read_be32(pkt + 4U);
    out->ntp_seconds = (uint64_t)read_be32(pkt + 8U);
    out->ntp_fraction = read_be32(pkt + 12U);
    out->rtp_timestamp = read_be32(pkt + 16U);
    return true;
}

bool airplay_timing_parse_reply(const uint8_t *pkt, size_t len,
                                airplay_timing_reply_t *out)
{
    if (pkt == NULL || out == NULL || len < 32U) return false;
    memset(out, 0, sizeof(*out));
    if (pkt[0] != 0x80U || pkt[1] != 0xd3U) return false;
    out->valid = true;
    /* Reply layout: [0..1] header, [2..3] seq, [4..7] filler, [8..15] origin
     * receive timestamp, [16..23] receive timestamp, [24..31] transmit. */
    out->receive = read_be64(pkt + 16U);
    out->transmit = read_be64(pkt + 24U);
    return true;
}

size_t airplay_challenge_input(const uint8_t *challenge, size_t challenge_len,
                               const uint8_t ip[4], const uint8_t mac[6],
                               uint8_t out[48])
{
    memset(out, 0, 48U);
    if (challenge_len > 16U) challenge_len = 16U;
    size_t used = 0U;
    if (challenge != NULL && challenge_len > 0U) {
        memcpy(out, challenge, challenge_len);
        used = challenge_len;
    }
    if (ip != NULL) {
        memcpy(out + used, ip, 4U);
        used += 4U;
    }
    if (mac != NULL) {
        memcpy(out + used, mac, 6U);
        used += 6U;
    }
    return used < 32U ? 32U : used;
}

void airplay_format_device_id(const uint8_t mac[6], char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U) return;
    if (mac == NULL) {
        out[0] = '\0';
        return;
    }
    (void)snprintf(out, out_size, "%02X%02X%02X%02X%02X%02X",
                   mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void airplay_raop_instance(const uint8_t mac[6], const char *device_name,
                           char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U) return;
    char id[16];
    airplay_format_device_id(mac, id, sizeof(id));
    const char *name = device_name != NULL && device_name[0] != '\0'
        ? device_name : "yankivo";
    /* mDNS instance label max 63 bytes; keep "@" + short name. */
    (void)snprintf(out, out_size, "%s@%.48s", id, name);
}

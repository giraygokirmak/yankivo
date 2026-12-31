#ifndef YANKIVO_AIRPLAY_PROTO_H
#define YANKIVO_AIRPLAY_PROTO_H

/* Host-testable pure helpers for the AirPlay (RAOP, AirPlay 1) receiver:
 * base64, SDP/ANNOUNCE parsing, RTSP header lookup, RTP/control/timing
 * packet parsing and the Apple-Challenge buffer layout. No network or crypto
 * calls live here. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Lenient base64 (whitespace ignored). Returns decoded length or -1. */
int airplay_b64_decode(const char *input, size_t input_len, uint8_t *out,
                       size_t out_capacity);
size_t airplay_b64_encode(const uint8_t *input, size_t input_len, char *out,
                          size_t out_capacity);

typedef struct {
    bool ok;
    bool has_rtpmap;
    bool pcm_l16;          /* a=rtpmap:96 L16/44100/2 uncompressed PCM */
    bool alac;             /* a=fmtp: ALAC parameters present */
    bool encrypted;        /* a=rsa aes key + iv present */
    bool has_aesiv;
    bool has_rsa_key;
    uint8_t aesiv[16];
    char rsa_key[1024];    /* base64 text as received (bounded) */
    int fmtp[12];
    uint32_t frames_per_packet;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bit_depth;
} airplay_sdp_t;

/* Parses the SDP body of an RTSP ANNOUNCE. Unknown codecs still set `ok`
 * (the caller rejects unsupported combinations) so the error is precise. */
bool airplay_sdp_parse(const char *sdp, size_t len, airplay_sdp_t *out);

/* Case-insensitive header lookup inside a NUL-terminated RTSP head block.
 * Returns pointer to the value (leading whitespace skipped) or NULL; when
 * value_len is non-NULL it receives the value length without CR/LF. */
const char *airplay_header_get(const char *head, const char *name,
                               size_t *value_len);

typedef struct {
    uint8_t packet_type;   /* 0x60 audio, 0x56 resend, 0x54/0x55 others */
    bool marker;
    uint8_t payload_type;
    uint16_t seq;
    uint32_t timestamp;
    uint32_t ssrc;
    const uint8_t *payload;
    size_t payload_len;
} airplay_rtp_t;

bool airplay_rtp_parse(const uint8_t *pkt, size_t len, airplay_rtp_t *out);

typedef struct {
    bool valid;
    uint16_t flags;
    uint32_t rtp_timestamp_less_latency;
    uint64_t ntp_seconds;
    uint32_t ntp_fraction;
    uint32_t rtp_timestamp;
} airplay_sync_t;

bool airplay_control_parse_sync(const uint8_t *pkt, size_t len,
                                airplay_sync_t *out);

typedef struct {
    bool valid;
    uint64_t receive;
    uint64_t transmit;
} airplay_timing_reply_t;

bool airplay_timing_parse_reply(const uint8_t *pkt, size_t len,
                                airplay_timing_reply_t *out);

/* Builds the RSA-PKCS1v15 signed challenge input: challenge bytes followed by
 * the 4-byte IPv4 address and 6-byte MAC, zero-padded to at least 32 bytes. */
size_t airplay_challenge_input(const uint8_t *challenge, size_t challenge_len,
                               const uint8_t ip[4], const uint8_t mac[6],
                               uint8_t out[48]);

/* Stable AirPlay device id ("AABBCCDDEEFF") and RAOP service instance
 * ("AABBCCDDEEFF@DeviceName") derived from the STA MAC. */
void airplay_format_device_id(const uint8_t mac[6], char *out, size_t out_size);
void airplay_raop_instance(const uint8_t mac[6], const char *device_name,
                           char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
#endif

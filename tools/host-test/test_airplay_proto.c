/* Host-only protocol helper tests for the AirPlay (RAOP, AirPlay 1) receiver.
 * These exercise pure parsing/encoding helpers; they are not AirPlay or
 * hardware acceptance evidence. */
#include "airplay_proto.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_base64_roundtrip_and_rejections(void)
{
    const char *in = "AirPlay test bytes!";
    uint8_t raw[64];
    char enc[128];
    const size_t in_len = strlen(in);
    const size_t elen = airplay_b64_encode((const uint8_t *)in, in_len, enc, sizeof(enc));
    TEST_ASSERT_GREATER_THAN(0, elen);
    const int n = airplay_b64_decode(enc, elen, raw, sizeof(raw));
    TEST_ASSERT_EQUAL_INT((int)in_len, n);
    TEST_ASSERT_EQUAL_MEMORY(in, raw, in_len);
    TEST_ASSERT_EQUAL_INT(-1, airplay_b64_decode("***", 3, raw, sizeof(raw)));
    TEST_ASSERT_EQUAL_INT(-1, airplay_b64_decode("AAAA", 4, raw, 2));
    /* Decoder ignores CR/LF and padding. */
    const uint8_t known[2] = {0xfb, 0xff};
    const int kn = airplay_b64_decode("+/8=\r\n", 6, raw, sizeof(raw));
    TEST_ASSERT_EQUAL_INT(2, kn);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(known, raw, 2);
}

static void test_sdp_parses_alac_and_l16(void)
{
    const char *alac_sdp =
        "v=0\r\n"
        "o=iTunes 123 0 IN IP4 192.168.1.50\r\n"
        "s=iTunes\r\n"
        "m=audio 0 RTP/AVP 96\r\n"
        "a=rtpmap:96 applelossless\r\n"
        "a=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100\r\n"
        "a=aesiv:AAAAAAAAAAAAAAAAAAAAAA==\r\n"
        "a=rsa aeskey:QUJD\r\n";
    airplay_sdp_t sdp;
    TEST_ASSERT_TRUE(airplay_sdp_parse(alac_sdp, strlen(alac_sdp), &sdp));
    TEST_ASSERT_TRUE(sdp.ok);
    TEST_ASSERT_TRUE(sdp.alac);
    TEST_ASSERT_FALSE(sdp.pcm_l16);
    TEST_ASSERT_TRUE(sdp.encrypted);
    TEST_ASSERT_EQUAL_UINT32(352, sdp.frames_per_packet);
    TEST_ASSERT_EQUAL_UINT32(44100, sdp.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(2, sdp.channels);
    TEST_ASSERT_EQUAL_UINT8(16, sdp.bit_depth);
    TEST_ASSERT_EQUAL_INT(96, sdp.fmtp[0]);
    TEST_ASSERT_EQUAL_INT(352, sdp.fmtp[1]);
    TEST_ASSERT_EQUAL_INT(16, sdp.fmtp[3]);
    TEST_ASSERT_EQUAL_INT(40, sdp.fmtp[4]);
    TEST_ASSERT_EQUAL_INT(44100, sdp.fmtp[11]);
    TEST_ASSERT_EQUAL_STRING("QUJD", sdp.rsa_key);
    const uint8_t zero_iv[16] = {0};
    TEST_ASSERT_EQUAL_MEMORY(zero_iv, sdp.aesiv, sizeof(zero_iv));

    const char *l16_sdp =
        "v=0\nm=audio 0 RTP/AVP 96\n"
        "a=rtpmap:96 L16/44100/2\n";
    TEST_ASSERT_TRUE(airplay_sdp_parse(l16_sdp, strlen(l16_sdp), &sdp));
    TEST_ASSERT_TRUE(sdp.pcm_l16);
    TEST_ASSERT_FALSE(sdp.alac);
    TEST_ASSERT_FALSE(sdp.encrypted);
    TEST_ASSERT_EQUAL_UINT32(44100, sdp.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(2, sdp.channels);

    /* pyatv ANNOUNCE carries L16 rtpmap plus an ALAC-shaped fmtp line. */
    const char *pyatv_sdp =
        "v=0\n\no=iTunes 123 0 IN IP4 192.168.1.50\n\ns=iTunes\n\n"
        "m=audio 0 RTP/AVP 96\n\na=rtpmap:96 L16/44100/2\n\n"
        "a=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100\n";
    TEST_ASSERT_TRUE(airplay_sdp_parse(pyatv_sdp, strlen(pyatv_sdp), &sdp));
    TEST_ASSERT_TRUE(sdp.pcm_l16);
    TEST_ASSERT_FALSE(sdp.alac);
    TEST_ASSERT_EQUAL_UINT32(352, sdp.frames_per_packet);

    const char *bad_sdp = "v=0\nm=audio 0 RTP/AVP 96\n";
    airplay_sdp_t bad;
    TEST_ASSERT_FALSE(airplay_sdp_parse(bad_sdp, strlen(bad_sdp), &bad));
    TEST_ASSERT_FALSE(bad.ok);
}

static void test_header_lookup_is_case_insensitive(void)
{
    const char *head =
        "SETUP rtsp://192.168.1.103/123 RTSP/1.0\r\n"
        "CSeq: 4\r\n"
        "Transport: RTP/AVP/UDP;unicast;control_port=6001;timing_port=6002\r\n"
        "Content-Length: 12\r\n\r\n";
    size_t len = 0U;
    const char *v = airplay_header_get(head, "CSEQ", &len);
    TEST_ASSERT_NOT_NULL(v);
    TEST_ASSERT_EQUAL_UINT32(1U, len);
    TEST_ASSERT_EQUAL_INT('4', v[0]);
    v = airplay_header_get(head, "transport", &len);
    TEST_ASSERT_NOT_NULL(v);
    TEST_ASSERT_EQUAL_UINT32(strlen("RTP/AVP/UDP;unicast;control_port=6001;timing_port=6002"), len);
    TEST_ASSERT_NULL(airplay_header_get(head, "Missing", NULL));
}

static void test_rtp_audio_and_resend_parsing(void)
{
    uint8_t pkt[12 + 16];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x80;
    pkt[1] = 0x60;
    pkt[2] = 0x00;
    pkt[3] = 0x2a;
    pkt[4] = 0x00;
    pkt[5] = 0x01;
    pkt[6] = 0x02;
    pkt[7] = 0x03;
    pkt[8] = 0xde;
    pkt[9] = 0xad;
    pkt[10] = 0xbe;
    pkt[11] = 0xef;
    for (size_t i = 0; i < 16; ++i) pkt[12 + i] = (uint8_t)i;
    airplay_rtp_t rtp;
    TEST_ASSERT_TRUE(airplay_rtp_parse(pkt, sizeof(pkt), &rtp));
    TEST_ASSERT_EQUAL_UINT8(0x60, rtp.packet_type);
    TEST_ASSERT_EQUAL_UINT16(42, rtp.seq);
    TEST_ASSERT_EQUAL_UINT32(0x00010203, rtp.timestamp);
    TEST_ASSERT_EQUAL_UINT32(0xdeadbeef, rtp.ssrc);
    TEST_ASSERT_EQUAL_UINT32(16, rtp.payload_len);
    TEST_ASSERT_EQUAL_UINT8(0, rtp.payload[0]);

    /* Resend wrapper: 4 extra bytes before the RTP header. */
    uint8_t resend[4 + sizeof(pkt)];
    resend[0] = 0x80;
    resend[1] = 0x56;
    resend[2] = 0;
    resend[3] = 1;
    memcpy(resend + 4, pkt, sizeof(pkt));
    airplay_rtp_t r2;
    TEST_ASSERT_TRUE(airplay_rtp_parse(resend + 4, sizeof(pkt), &r2));
    TEST_ASSERT_EQUAL_UINT16(42, r2.seq);

    /* Extension header skipped correctly. */
    uint8_t ext[12 + 4 + 4 + 8];
    memset(ext, 0, sizeof(ext));
    ext[0] = 0x90; /* version 2 + extension bit */
    ext[1] = 0x60;
    ext[14] = 0x00;
    ext[15] = 0x01; /* one 32-bit extension word */
    TEST_ASSERT_TRUE(airplay_rtp_parse(ext, sizeof(ext), &rtp));
    TEST_ASSERT_EQUAL_UINT32(8, rtp.payload_len);
    TEST_ASSERT_FALSE(airplay_rtp_parse(ext, 10, &rtp));
}

static void test_control_sync_and_timing_reply(void)
{
    uint8_t sync[20];
    memset(sync, 0, sizeof(sync));
    sync[0] = 0x80;
    sync[1] = 0xd4;
    sync[2] = 0x00;
    sync[3] = 0x07;
    sync[4] = 0x11;
    sync[5] = 0x22;
    sync[6] = 0x33;
    sync[7] = 0x44;
    sync[8] = 0x11;
    sync[9] = 0x22;
    sync[10] = 0x33;
    sync[11] = 0x44;
    sync[12] = 0x80;
    sync[13] = 0x00;
    sync[14] = 0x00;
    sync[15] = 0x00;
    sync[16] = 0xaa;
    sync[17] = 0xbb;
    sync[18] = 0xcc;
    sync[19] = 0xdd;
    airplay_sync_t s;
    TEST_ASSERT_TRUE(airplay_control_parse_sync(sync, sizeof(sync), &s));
    TEST_ASSERT_TRUE(s.valid);
    TEST_ASSERT_EQUAL_UINT16(7, s.flags);
    TEST_ASSERT_EQUAL_UINT32(0x11223344, s.rtp_timestamp_less_latency);
    TEST_ASSERT_EQUAL_UINT64(0x11223344ULL, s.ntp_seconds);
    TEST_ASSERT_EQUAL_UINT32(0x80000000U, s.ntp_fraction);
    TEST_ASSERT_EQUAL_UINT32(0xaabbccdd, s.rtp_timestamp);
    sync[1] = 0x60;
    TEST_ASSERT_FALSE(airplay_control_parse_sync(sync, sizeof(sync), &s));

    /* RAOP resend request: 0x80 0xd5 (type 0x55 + marker), seq=1, first
     * missed seq, count. */
    uint8_t req[8];
    const uint8_t expected[8] = {0x80, 0xd5, 0x00, 0x01, 0x12, 0x34, 0x00, 0x05};
    TEST_ASSERT_EQUAL_UINT32(8, airplay_resend_request_build(0x1234, 5, req));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, req, 8);
    TEST_ASSERT_EQUAL_UINT32(0, airplay_resend_request_build(1, 1, NULL));

    uint8_t reply[32];
    memset(reply, 0, sizeof(reply));
    reply[0] = 0x80;
    reply[1] = 0xd3;
    /* Receive/transmit are the two big-endian NTP timestamps. */
    reply[16] = 0x01;
    reply[23] = 0x02;
    reply[24] = 0x03;
    reply[31] = 0x04;
    airplay_timing_reply_t t;
    TEST_ASSERT_TRUE(airplay_timing_parse_reply(reply, sizeof(reply), &t));
    TEST_ASSERT_EQUAL_UINT64(0x0100000000000002ULL, t.receive);
    TEST_ASSERT_EQUAL_UINT64(0x0300000000000004ULL, t.transmit);
    TEST_ASSERT_FALSE(airplay_timing_parse_reply(reply, 31, &t));
}

static void test_challenge_input_and_ids(void)
{
    const uint8_t challenge[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const uint8_t ip[4] = {192, 168, 1, 50};
    const uint8_t mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    uint8_t out[48];
    const size_t len = airplay_challenge_input(challenge, 16, ip, mac, out);
    TEST_ASSERT_EQUAL_UINT32(32, len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(challenge, out, 16);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ip, out + 16, 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, out + 20, 6);
    for (size_t i = 26; i < 32; ++i) TEST_ASSERT_EQUAL_UINT8(0, out[i]);
    /* Short challenge still yields the 32-byte minimum block. */
    const size_t len8 = airplay_challenge_input(challenge, 8, ip, mac, out);
    TEST_ASSERT_EQUAL_UINT32(32, len8);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ip, out + 8, 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, out + 12, 6);

    char id[16];
    airplay_format_device_id(mac, id, sizeof(id));
    TEST_ASSERT_EQUAL_STRING("AABBCCDDEEFF", id);
    char instance[64];
    airplay_raop_instance(mac, "Salon", instance, sizeof(instance));
    TEST_ASSERT_EQUAL_STRING("AABBCCDDEEFF@Salon", instance);
    airplay_raop_instance(mac, "", instance, sizeof(instance));
    TEST_ASSERT_EQUAL_STRING("AABBCCDDEEFF@yankivo", instance);
}

typedef struct {
    uint16_t seqs[512];
    size_t count;
} emit_log_t;

static void record_emit(void *ctx, const uint8_t *payload, size_t len)
{
    emit_log_t *log = (emit_log_t *)ctx;
    if (log->count < 512U) log->seqs[log->count++] = (uint16_t)(payload[0] | (payload[1] << 8));
    (void)len;
}

typedef struct {
    uint16_t first[64];
    uint16_t count[64];
    size_t calls;
} resend_log_t;

static void record_resend(void *ctx, uint16_t first, uint16_t count)
{
    resend_log_t *log = (resend_log_t *)ctx;
    if (log->calls < 64U) {
        log->first[log->calls] = first;
        log->count[log->calls] = count;
    }
    log->calls++;
}

static void push_seq(airplay_reorder_t *r, emit_log_t *out, uint16_t seq,
                     int64_t now)
{
    uint8_t payload[2] = {(uint8_t)(seq & 0xffU), (uint8_t)(seq >> 8)};
    airplay_reorder_push(r, seq, payload, sizeof(payload), false, now,
                         record_emit, out);
}

static void test_reorder_in_order_and_reorder(void)
{
    enum { SLOTS = 16, CAP = 8 };
    static airplay_reorder_slot_t slots[SLOTS];
    static uint8_t data[SLOTS * CAP];
    airplay_reorder_t r;
    emit_log_t out = {0};
    airplay_reorder_init(&r, slots, data, SLOTS, CAP);

    /* In-order stream passes straight through. */
    push_seq(&r, &out, 100, 1000);
    push_seq(&r, &out, 101, 2000);
    TEST_ASSERT_EQUAL_UINT32(2, out.count);
    TEST_ASSERT_EQUAL_UINT16(100, out.seqs[0]);
    TEST_ASSERT_EQUAL_UINT16(101, out.seqs[1]);

    /* Late packet 103 arrives before 102: buffered, then both emitted in
     * sequence order when 102 catches up. */
    push_seq(&r, &out, 103, 3000);
    TEST_ASSERT_EQUAL_UINT32(2, out.count);
    TEST_ASSERT_EQUAL_UINT32(1, r.queued);
    push_seq(&r, &out, 102, 4000);
    TEST_ASSERT_EQUAL_UINT32(4, out.count);
    TEST_ASSERT_EQUAL_UINT16(102, out.seqs[2]);
    TEST_ASSERT_EQUAL_UINT16(103, out.seqs[3]);
    TEST_ASSERT_EQUAL_UINT32(0, r.queued);

    /* Duplicate/late packets are ignored and counted. */
    push_seq(&r, &out, 102, 5000);
    TEST_ASSERT_EQUAL_UINT32(4, out.count);
    TEST_ASSERT_EQUAL_UINT32(1, r.duplicate_packets);
}

static void test_reorder_resend_and_giveup(void)
{
    enum { SLOTS = 16, CAP = 8 };
    static airplay_reorder_slot_t slots[SLOTS];
    static uint8_t data[SLOTS * CAP];
    airplay_reorder_t r;
    emit_log_t out = {0};
    resend_log_t req = {0};
    airplay_reorder_init(&r, slots, data, SLOTS, CAP);
    r.wait_us = 100;
    r.retry_us = 200;
    r.giveup_us = 1000;

    push_seq(&r, &out, 10, 1000);
    push_seq(&r, &out, 12, 1100); /* 11 missing */
    push_seq(&r, &out, 13, 1200);
    TEST_ASSERT_EQUAL_UINT32(1, out.count);
    TEST_ASSERT_EQUAL_UINT32(2, r.queued);

    /* Before the reorder wait elapses nothing is requested. */
    TEST_ASSERT_FALSE(airplay_reorder_tick(&r, 1050, record_resend, &req,
                                           record_emit, &out));
    TEST_ASSERT_EQUAL_UINT32(0, req.calls);

    /* After wait_us, the missing run is requested. */
    TEST_ASSERT_TRUE(airplay_reorder_tick(&r, 1250, record_resend, &req,
                                          record_emit, &out));
    TEST_ASSERT_EQUAL_UINT32(1, req.calls);
    TEST_ASSERT_EQUAL_UINT16(11, req.first[0]);
    TEST_ASSERT_EQUAL_UINT16(1, req.count[0]);

    /* Retries are rate-limited by retry_us. */
    TEST_ASSERT_FALSE(airplay_reorder_tick(&r, 1300, record_resend, &req,
                                           record_emit, &out));
    TEST_ASSERT_TRUE(airplay_reorder_tick(&r, 1450, record_resend, &req,
                                          record_emit, &out));
    TEST_ASSERT_EQUAL_UINT32(2, req.calls);

    /* A resend arrives and the stream drains in order. */
    uint8_t p11[2] = {11, 0};
    airplay_reorder_push(&r, 11, p11, sizeof(p11), true, 1500,
                         record_emit, &out);
    TEST_ASSERT_EQUAL_UINT32(4, out.count);
    TEST_ASSERT_EQUAL_UINT16(11, out.seqs[1]);
    TEST_ASSERT_EQUAL_UINT16(12, out.seqs[2]);
    TEST_ASSERT_EQUAL_UINT16(13, out.seqs[3]);
    TEST_ASSERT_EQUAL_UINT32(1, r.resend_packets);

    /* Missing packet never arrives: after giveup_us it is skipped and the
     * buffered successor is played instead of stalling forever. */
    push_seq(&r, &out, 15, 2000); /* 14 missing */
    push_seq(&r, &out, 16, 2100);
    TEST_ASSERT_EQUAL_UINT32(4, out.count);
    /* Past wait_us the missing 14 is requested. */
    TEST_ASSERT_TRUE(airplay_reorder_tick(&r, 2500, record_resend, &req,
                                          record_emit, &out));
    /* Past giveup_us it is skipped and the buffered successors play. */
    TEST_ASSERT_FALSE(airplay_reorder_tick(&r, 3100, record_resend, &req,
                                           record_emit, &out));
    TEST_ASSERT_EQUAL_UINT32(6, out.count);
    TEST_ASSERT_EQUAL_UINT16(15, out.seqs[4]);
    TEST_ASSERT_EQUAL_UINT16(16, out.seqs[5]);
    TEST_ASSERT_EQUAL_UINT32(1, r.skipped_packets);
}

static void test_reorder_window_jump_keeps_buffered_audio(void)
{
    enum { SLOTS = 16, CAP = 8 };
    static airplay_reorder_slot_t slots[SLOTS];
    static uint8_t data[SLOTS * CAP];
    airplay_reorder_t r;
    emit_log_t out = {0};
    airplay_reorder_init(&r, slots, data, SLOTS, CAP);

    /* Head stalls at 21 (missing) while packets 22..28 buffer. */
    push_seq(&r, &out, 20, 1000);
    for (uint16_t s = 22; s <= 28; ++s) push_seq(&r, &out, s, 1100 + s);
    TEST_ASSERT_EQUAL_UINT32(1, out.count);
    TEST_ASSERT_EQUAL_UINT32(7, r.queued);
    TEST_ASSERT_EQUAL_UINT32(7, airplay_reorder_ahead(&r));

    /* Sender jumps to 100 (beyond the whole window). Playable buffered
     * packets 22..28 must still be emitted in order (21 skipped) instead of
     * being discarded. */
    push_seq(&r, &out, 100, 5000);
    TEST_ASSERT_EQUAL_UINT32(9, out.count);
    TEST_ASSERT_EQUAL_UINT16(22, out.seqs[1]);
    TEST_ASSERT_EQUAL_UINT16(28, out.seqs[7]);
    TEST_ASSERT_EQUAL_UINT16(100, out.seqs[8]);
    TEST_ASSERT_EQUAL_UINT32(0, r.queued);
    TEST_ASSERT_EQUAL_UINT32(1, r.jump_events);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_base64_roundtrip_and_rejections);
    RUN_TEST(test_sdp_parses_alac_and_l16);
    RUN_TEST(test_header_lookup_is_case_insensitive);
    RUN_TEST(test_rtp_audio_and_resend_parsing);
    RUN_TEST(test_control_sync_and_timing_reply);
    RUN_TEST(test_challenge_input_and_ids);
    RUN_TEST(test_reorder_in_order_and_reorder);
    RUN_TEST(test_reorder_resend_and_giveup);
    RUN_TEST(test_reorder_window_jump_keeps_buffered_audio);
    puts("HOST-UNIT AirPlay protocol helpers only: no AirPlay/hardware acceptance claim");
    return UNITY_END();
}

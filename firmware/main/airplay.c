#include "airplay.h"

#include "airplay_proto.h"
#include "audio.h"
#include "memory_plan.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "mbedtls/aes.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/md.h"
#include "mbedtls/pk.h"
#include "mbedtls/rsa.h"
#include "uart_bridge.h"

#include "third_party/alac.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AP_RTSP_PORT 5000
#define AP_RTSP_TASK_STACK 16384U
/* The RTSP/UDP task must wake promptly for every ~8 ms RTP packet even while
 * Wi-Fi/lwIP/AFE/AirPlay-wake work runs on core 0; priority 4 was below the
 * network tasks and let the UDP receive mailbox overflow. Only an active
 * AirPlay session needs that real-time priority: keep the idle listener at
 * the original low priority (4) because it shares core 1 with the TTS/AFE
 * pacer (priority 19) and at priority 20 its select loop preempted the pacer
 * even when no AirPlay client was connected (choppy TTS/wake). The task is
 * promoted to AP_RTSP_TASK_PRIO while a session is active and demoted again
 * on session stop. A/B measurements on the same stream lost ~30% more
 * packets when it shared core 0 with the Wi-Fi driver task, so keep core 1. */
#define AP_RTSP_TASK_PRIO 20
#define AP_RTSP_TASK_IDLE_PRIO 4
/* While AirPlay is parked for a voice turn the RTSP task must keep buffering
 * incoming packets but must not outrank the TTS pacer (19) or wake/AFE. */
#define AP_RTSP_TASK_PARKED_PRIO 12
#define AP_RTSP_TASK_CORE 1
#define AP_MAX_CLIENTS 2
#define AP_RX_CAPACITY 4096U
#define AP_HEAD_CAPACITY 1024U
#define AP_BODY_CAPACITY 4096U
#define AP_PACKET_CAPACITY 2048U
#define AP_OUTPUT_RATE 48000U
#define AP_OUT_FRAMES 480U
#define AP_OUT_BYTES (AP_OUT_FRAMES * 2U * 4U)
#define AP_RING_BLOCKS 600U /* ~6 s of 48 kHz stereo S16 audio in PSRAM */
#define AP_RING_BLOCK_SAMPLES (AP_OUT_FRAMES * 2U)
#define AP_RING_BLOCK_BYTES (AP_RING_BLOCK_SAMPLES * 2U)
#define AP_SELECT_TIMEOUT_MS 10
#define AP_AUDIO_START_ATTEMPTS 150U
#define AP_AUDIO_START_DELAY_MS 20U
/* Decoupled transmit pacer: the RTSP/UDP task only decodes into the PSRAM
 * ring, while this task owns the blocking i2s_channel_write() pacing. It is
 * pinned to the application core (where lwIP/Wi-Fi do not run) above the
 * network tasks, like the TTS pacer in portal_server.c. Without this split
 * the UDP receive queue overflowed during every blocking I2S write. */
#define AP_TX_TASK_STACK 6144U
#define AP_TX_TASK_PRIO 19
#define AP_TX_TASK_CORE 1
/* Start playback once 600 ms of decoded PCM is buffered. The RAOP reorder +
 * resend buffer now absorbs Wi-Fi/UDP jitter, so the ring only needs a short
 * start cushion; this keeps the time to first audio under a second while
 * still bridging ordinary packet bursts. */
#define AP_TX_PRIME_BLOCKS 60U
/* RAOP reorder/resend window: 256 sequence slots (~2 s of 352-frame packets
 * at 125 pps, 512 KiB in PSRAM). Wi-Fi bursts on this link deliver packets
 * in clumps separated by 50-300 ms. Late packets are re-ordered into
 * sequence; missing ones are requested from the sender's control port with a
 * RAOP RESEND (0x80 0xd5) after a normal burst window, retried without
 * flooding the airtime, and finally skipped after ~1.2 s so playback never
 * stalls forever. */
#define AP_REORDER_SLOTS 256U
#define AP_REORDER_WAIT_US 120000
#define AP_REORDER_RETRY_US 300000
#define AP_REORDER_GIVEUP_US 1200000
#define AP_REORDER_REQUEST_BUDGET 16U

/* Static RSA-1024 private key accepted by AirPlay senders for the
 * Apple-Challenge response and the AES session key (same key convention as
 * open-source AirPlay receivers). Not a secret: it only protects LAN RAOP. */
static const uint8_t kAirplayRsaKeyDer[] = {
    0x30, 0x82, 0x04, 0xa5, 0x02, 0x01, 0x00, 0x02, 0x82, 0x01, 0x01, 0x00,
    0xe7, 0xd7, 0x44, 0xf2, 0xa2, 0xe2, 0x78, 0x8b, 0x6c, 0x1f, 0x55, 0xa0,
    0x8e, 0xb7, 0x05, 0x44, 0xa8, 0xfa, 0x79, 0x45, 0xaa, 0x8b, 0xe6, 0xc6,
    0x2c, 0xe5, 0xf5, 0x1c, 0xbd, 0xd4, 0xdc, 0x68, 0x42, 0xfe, 0x3d, 0x10,
    0x83, 0xdd, 0x2e, 0xde, 0xc1, 0xbf, 0xd4, 0x25, 0x2d, 0xc0, 0x2e, 0x6f,
    0x39, 0x8b, 0xdf, 0x0e, 0x61, 0x48, 0xea, 0x84, 0x85, 0x5e, 0x2e, 0x44,
    0x2d, 0xa6, 0xd6, 0x26, 0x64, 0xf6, 0x74, 0xa1, 0xf3, 0x04, 0x92, 0x9a,
    0xde, 0x4f, 0x68, 0x93, 0xef, 0x2d, 0xf6, 0xe7, 0x11, 0xa8, 0xc7, 0x7a,
    0x0d, 0x91, 0xc9, 0xd9, 0x80, 0x82, 0x2e, 0x50, 0xd1, 0x29, 0x22, 0xaf,
    0xea, 0x40, 0xea, 0x9f, 0x0e, 0x14, 0xc0, 0xf7, 0x69, 0x38, 0xc5, 0xf3,
    0x88, 0x2f, 0xc0, 0x32, 0x3d, 0xd9, 0xfe, 0x55, 0x15, 0x5f, 0x51, 0xbb,
    0x59, 0x21, 0xc2, 0x01, 0x62, 0x9f, 0xd7, 0x33, 0x52, 0xd5, 0xe2, 0xef,
    0xaa, 0xbf, 0x9b, 0xa0, 0x48, 0xd7, 0xb8, 0x13, 0xa2, 0xb6, 0x76, 0x7f,
    0x6c, 0x3c, 0xcf, 0x1e, 0xb4, 0xce, 0x67, 0x3d, 0x03, 0x7b, 0x0d, 0x2e,
    0xa3, 0x0c, 0x5f, 0xff, 0xeb, 0x06, 0xf8, 0xd0, 0x8a, 0xdd, 0xe4, 0x09,
    0x57, 0x1a, 0x9c, 0x68, 0x9f, 0xef, 0x10, 0x72, 0x88, 0x55, 0xdd, 0x8c,
    0xfb, 0x9a, 0x8b, 0xef, 0x5c, 0x89, 0x43, 0xef, 0x3b, 0x5f, 0xaa, 0x15,
    0xdd, 0xe6, 0x98, 0xbe, 0xdd, 0xf3, 0x59, 0x96, 0x03, 0xeb, 0x3e, 0x6f,
    0x61, 0x37, 0x2b, 0xb6, 0x28, 0xf6, 0x55, 0x9f, 0x59, 0x9a, 0x78, 0xbf,
    0x50, 0x06, 0x87, 0xaa, 0x7f, 0x49, 0x76, 0xc0, 0x56, 0x2d, 0x41, 0x29,
    0x56, 0xf8, 0x98, 0x9e, 0x18, 0xa6, 0x35, 0x5b, 0xd8, 0x15, 0x97, 0x82,
    0x5e, 0x0f, 0xc8, 0x75, 0x34, 0x3e, 0xc7, 0x82, 0x11, 0x76, 0x25, 0xcd,
    0xbf, 0x98, 0x44, 0x7b, 0x02, 0x03, 0x01, 0x00, 0x01, 0x02, 0x82, 0x01,
    0x01, 0x00, 0xe5, 0xf0, 0x0c, 0x72, 0xf5, 0x77, 0xd6, 0x04, 0xb9, 0xa4,
    0xce, 0x41, 0x22, 0xaa, 0x84, 0xb0, 0x17, 0x43, 0xec, 0x99, 0x5a, 0xcf,
    0xcc, 0x7f, 0x4a, 0xb2, 0x7c, 0x0b, 0x18, 0x7f, 0x90, 0x66, 0x5b, 0xe3,
    0x59, 0xdf, 0x12, 0x59, 0x81, 0x8d, 0xee, 0xed, 0x79, 0xd3, 0xb1, 0xef,
    0x84, 0x5e, 0x4d, 0xdd, 0xda, 0xc9, 0xa1, 0x55, 0x37, 0x3b, 0x5e, 0x27,
    0x0d, 0x8e, 0x13, 0x15, 0x00, 0x1a, 0x2e, 0x52, 0x7d, 0x54, 0xcd, 0xf9,
    0x00, 0x0a, 0x57, 0x68, 0xbc, 0x98, 0xd4, 0x44, 0x6b, 0x37, 0xbb, 0xbd,
    0x00, 0xb2, 0x9d, 0xd8, 0xb5, 0x30, 0x62, 0x13, 0x3b, 0x2a, 0x6e, 0x77,
    0xf4, 0xee, 0x32, 0x50, 0x56, 0x22, 0x90, 0x4d, 0xa7, 0x20, 0xfb, 0x1c,
    0x12, 0xc0, 0x39, 0x96, 0xda, 0x71, 0x3a, 0x05, 0x06, 0x09, 0x8e, 0xdb,
    0xed, 0xec, 0xf9, 0x36, 0xd0, 0xfa, 0x9c, 0xbd, 0x59, 0x29, 0xab, 0xb0,
    0xed, 0xa3, 0x57, 0x99, 0x50, 0x2f, 0x98, 0x94, 0xdc, 0xb8, 0xfc, 0x56,
    0x9a, 0x89, 0x2d, 0x17, 0x78, 0x03, 0x24, 0xa2, 0xb6, 0xc3, 0x16, 0x6e,
    0x34, 0x67, 0x09, 0x13, 0x4b, 0x85, 0x40, 0x41, 0xb8, 0x67, 0x70, 0x6b,
    0x58, 0xfe, 0xf2, 0xa0, 0xdb, 0x92, 0x2b, 0x77, 0x62, 0x8b, 0x68, 0xe6,
    0x96, 0x93, 0xc7, 0xaf, 0x43, 0xbf, 0x2a, 0x73, 0xd0, 0xb7, 0x32, 0x37,
    0x7a, 0x0b, 0xa1, 0x7b, 0x44, 0xf0, 0x51, 0xe9, 0xbf, 0x79, 0x84, 0x9d,
    0xcb, 0x33, 0x32, 0x57, 0x1f, 0xd8, 0xa7, 0x09, 0x33, 0xc2, 0xd6, 0x0b,
    0xde, 0xc4, 0x79, 0x93, 0x4a, 0x3d, 0xac, 0xa4, 0x0b, 0xb6, 0xf2, 0xf3,
    0x7c, 0x0a, 0x9d, 0x07, 0x10, 0x6e, 0xad, 0xc8, 0xb3, 0x69, 0xa0, 0x3f,
    0x2f, 0x41, 0xc8, 0x80, 0x09, 0x8e, 0x8a, 0xdd, 0x46, 0x24, 0x0d, 0xac,
    0x68, 0xcc, 0x53, 0x54, 0xf3, 0x61, 0x02, 0x81, 0x81, 0x00, 0xf7, 0xe0,
    0xbf, 0x5a, 0x1e, 0x67, 0x18, 0x31, 0x9a, 0x8b, 0x62, 0x09, 0xc3, 0x17,
    0x14, 0x44, 0x04, 0x59, 0xf9, 0x73, 0x85, 0x66, 0x13, 0xb1, 0x7a, 0xe1,
    0x50, 0x8b, 0xb3, 0xe6, 0x31, 0x6e, 0x6b, 0x7f, 0x46, 0x2d, 0x2f, 0x7d,
    0x64, 0x41, 0x2b, 0x84, 0xb7, 0x6b, 0xc2, 0x3f, 0x2b, 0x0c, 0x35, 0x62,
    0x45, 0x52, 0x79, 0xb2, 0x43, 0xa9, 0xf7, 0x31, 0x6f, 0x95, 0x80, 0x07,
    0xb3, 0x4c, 0x61, 0xf7, 0x68, 0xe2, 0xd4, 0x4e, 0xd5, 0xff, 0x2b, 0x27,
    0x28, 0x17, 0xec, 0x32, 0xb3, 0xe4, 0x93, 0x92, 0x92, 0x28, 0xfa, 0xe7,
    0x8e, 0x77, 0x4c, 0xa0, 0xf7, 0x5e, 0xbd, 0x69, 0xd5, 0x92, 0x02, 0x79,
    0x8f, 0x11, 0x6e, 0x36, 0x0c, 0x64, 0x38, 0xb3, 0x2e, 0x1b, 0xd8, 0xb9,
    0xdc, 0x1e, 0x32, 0x32, 0xf0, 0xd3, 0x09, 0x18, 0x88, 0x3c, 0xc4, 0x3e,
    0xf8, 0xdd, 0xa2, 0x2c, 0x36, 0x91, 0x02, 0x81, 0x81, 0x00, 0xef, 0x6f,
    0xff, 0xf9, 0x94, 0xf1, 0xe5, 0x64, 0x41, 0xaa, 0x00, 0x35, 0xfd, 0x19,
    0xa0, 0xc8, 0xd6, 0xf0, 0x23, 0x78, 0xc7, 0x05, 0x80, 0xd9, 0xc4, 0x84,
    0x20, 0x79, 0x1d, 0xf4, 0x07, 0xc5, 0x91, 0xfb, 0x6e, 0xbf, 0xca, 0x32,
    0x2c, 0x30, 0x86, 0xdd, 0x90, 0x1f, 0xd2, 0xfa, 0xe1, 0xae, 0xbb, 0x64,
    0xad, 0xf6, 0xbb, 0x79, 0xff, 0x80, 0x51, 0xbe, 0xbd, 0x0c, 0xd8, 0x20,
    0xab, 0x89, 0x87, 0x40, 0x06, 0x01, 0xa7, 0xb2, 0xfe, 0x93, 0x90, 0xca,
    0xcc, 0x9a, 0xca, 0xb8, 0xed, 0x2b, 0xf9, 0x1d, 0x18, 0x6d, 0x8f, 0x69,
    0x64, 0x3d, 0x7e, 0xfe, 0x0f, 0x5d, 0x56, 0xdf, 0x75, 0x77, 0xa2, 0xd0,
    0x35, 0xea, 0x54, 0x13, 0xfc, 0x98, 0xd8, 0xf3, 0xf9, 0x08, 0xda, 0x05,
    0x9a, 0x37, 0x9d, 0xa4, 0xb1, 0xcc, 0x38, 0xf1, 0x5d, 0x56, 0x0a, 0x83,
    0xcc, 0x31, 0x71, 0x53, 0xc8, 0x4b, 0x02, 0x81, 0x81, 0x00, 0xd0, 0xeb,
    0xaf, 0xbc, 0x40, 0x25, 0xba, 0x81, 0x8c, 0x75, 0x70, 0x23, 0x34, 0x38,
    0x4e, 0x8f, 0x69, 0x6f, 0x80, 0x4d, 0x7a, 0xa0, 0xe7, 0x76, 0x4e, 0x50,
    0x7b, 0xb7, 0xd3, 0xdf, 0xef, 0xc7, 0xd6, 0x78, 0xc6, 0x68, 0x2d, 0x3f,
    0xad, 0x71, 0x34, 0x41, 0xbe, 0xea, 0xe7, 0x24, 0xa0, 0x9e, 0xc0, 0x9b,
    0xdc, 0x3b, 0xc0, 0x70, 0x9c, 0x91, 0x33, 0xd4, 0x89, 0xec, 0xe2, 0xa5,
    0x1a, 0xdd, 0x05, 0x31, 0x27, 0x49, 0x0f, 0x92, 0x86, 0xd1, 0x73, 0xc8,
    0xa4, 0x05, 0x4d, 0xc2, 0x0a, 0x57, 0x5c, 0x7e, 0x4c, 0x0c, 0x98, 0x34,
    0xf4, 0xa1, 0xde, 0x87, 0x49, 0x17, 0xa3, 0xe4, 0x00, 0xea, 0xf8, 0x85,
    0x06, 0x2d, 0xb5, 0xcb, 0x7e, 0x34, 0x36, 0x89, 0xe7, 0x11, 0xf7, 0x5f,
    0xe7, 0x83, 0xd7, 0xe1, 0x91, 0x92, 0xfd, 0x76, 0x9c, 0xd5, 0x42, 0xbe,
    0xa4, 0xb9, 0x01, 0x07, 0xec, 0xd1, 0x02, 0x81, 0x80, 0x7f, 0x40, 0x18,
    0xdc, 0x7d, 0xea, 0x29, 0x2d, 0xa5, 0x30, 0x42, 0x38, 0x6f, 0x31, 0x05,
    0xa0, 0x77, 0x8a, 0xdc, 0x6f, 0x3d, 0xe6, 0x90, 0xda, 0x2b, 0x74, 0xc5,
    0x05, 0x59, 0x83, 0xed, 0xf5, 0x74, 0x66, 0x1a, 0x2f, 0xd7, 0xb7, 0xde,
    0x80, 0x53, 0xcc, 0xc0, 0xe2, 0x08, 0xf0, 0xc8, 0xac, 0x62, 0x6f, 0x59,
    0x7d, 0x3d, 0x99, 0xd2, 0xce, 0x51, 0xa3, 0x7b, 0x39, 0xae, 0x4b, 0x7e,
    0x9e, 0xf2, 0xc0, 0x75, 0xf0, 0xbf, 0x3d, 0x83, 0xca, 0xcd, 0x32, 0xda,
    0x96, 0x91, 0x92, 0xc2, 0x89, 0x92, 0x35, 0x82, 0x5c, 0x07, 0xd1, 0xcd,
    0x32, 0x59, 0xa1, 0x90, 0x6c, 0xdc, 0xd4, 0x99, 0xcb, 0x61, 0x3e, 0x22,
    0xc9, 0x4c, 0xb1, 0xea, 0x97, 0x19, 0x06, 0x60, 0x9d, 0xf1, 0xb0, 0xf4,
    0x8b, 0x06, 0x3f, 0x17, 0x37, 0x20, 0x34, 0x36, 0x94, 0x99, 0xb5, 0xfd,
    0xf9, 0x70, 0xef, 0x44, 0x0d, 0x02, 0x81, 0x81, 0x00, 0x90, 0x4e, 0xe9,
    0x20, 0xf9, 0x44, 0xef, 0x5a, 0xaf, 0x7c, 0x94, 0x20, 0xa0, 0x0f, 0x5e,
    0x9b, 0x48, 0x08, 0x2c, 0x0b, 0x84, 0xe0, 0xfb, 0xb5, 0xdd, 0xa2, 0xa2,
    0x26, 0x77, 0xdf, 0xb7, 0xb8, 0x48, 0x8d, 0xb2, 0xbe, 0xe6, 0x4c, 0x9b,
    0xdd, 0x3c, 0xac, 0x66, 0xfa, 0x32, 0x0e, 0x76, 0xf7, 0x1c, 0xe2, 0xaf,
    0x22, 0x72, 0xbb, 0xbd, 0x76, 0xca, 0xb9, 0x4e, 0x08, 0x4a, 0x0c, 0x41,
    0xd9, 0xb0, 0x77, 0x1d, 0xc6, 0x33, 0x40, 0xc1, 0xac, 0xcf, 0x5a, 0x89,
    0xda, 0x01, 0xb4, 0x37, 0x98, 0x6f, 0x26, 0x9c, 0xf0, 0xc2, 0x16, 0xe1,
    0x5e, 0xa1, 0x4a, 0x03, 0x8c, 0xda, 0x69, 0x2a, 0xf0, 0xeb, 0x6d, 0xb0,
    0x0e, 0x78, 0x80, 0x2b, 0x93, 0x25, 0x20, 0x4d, 0x2d, 0x20, 0x02, 0x8a,
    0x3f, 0x8c, 0xb1, 0x34, 0x68, 0xe8, 0x0f, 0x64, 0x18, 0x8e, 0x10, 0x46,
    0xba, 0x1b, 0xe4, 0x58, 0xa6,
};

#define AP_NTP_UNIX_OFFSET 2208988800ULL

/* ---- shared state ------------------------------------------------------ */
static airplay_callbacks_t s_callbacks;
static void *s_cb_ctx;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static volatile bool s_running;
static volatile bool s_end_session_requested;
static volatile bool s_park_requested;
static volatile bool s_resume_requested;
static volatile bool s_parked_resume_pending;
static airplay_state_t s_state = AIRPLAY_STATE_IDLE;
static char s_error_code[24];
static char s_error_detail[128];
static char s_error_last_code[24];
static char s_device_name[33] = "yankivo";
static char s_device_id[13];
static uint8_t s_mac[6];
static volatile bool s_tcp_ready;
static volatile bool s_session_active;
static volatile bool s_parked;
static volatile bool s_audio_started;
static volatile bool s_audio_failed;
static volatile unsigned s_connections;
static volatile unsigned s_sample_rate;
static volatile unsigned s_channels;
static volatile uint32_t s_packets_received;
static volatile uint32_t s_packets_ignored;
static volatile uint32_t s_frames_decoded;
static volatile uint32_t s_resend_packets;
static volatile uint32_t s_resend_requests;
static volatile uint32_t s_packets_duplicate;
static volatile uint32_t s_seq_skips;
static volatile uint32_t s_reorder_wrap_drops;
static volatile uint32_t s_reorder_clears;
static volatile uint32_t s_packets_skipped;
static volatile uint32_t s_packets_cleared;
static volatile bool s_encrypted;
static volatile uint32_t s_last_sync_rtptime;
static volatile uint32_t s_last_record_rtptime;
static volatile uint32_t s_timing_sent;
static volatile bool s_timing_ready;
static uint32_t s_remote_ip;
static uint16_t s_timing_seq;
static TaskHandle_t s_timing_task;

typedef struct {
    bool valid;
    airplay_sdp_t sdp;
    uint8_t aes_key[16];
    mbedtls_aes_context aes;
    bool aes_ready;
    alac_file *alac;
    uint8_t *pcm;
    size_t pcm_capacity;
    uint8_t raw[AP_PACKET_CAPACITY];
    uint32_t frames_per_packet;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bit_depth;
    uint32_t resample_acc;
    int16_t out[AP_RING_BLOCK_SAMPLES];
    size_t out_frames;
    uint8_t i2s[AP_OUT_BYTES];
} ap_stream_t;

/* The AirPlay stream scratch, client receive buffers and RTSP response
 * buffers are large static DRAM consumers (~25 KB). Keep them in PSRAM BSS so
 * internal RAM stays available for the wake/AFE model and STT upload stacks. */
static EXT_RAM_BSS_ATTR ap_stream_t s_stream;
static float s_gain = 1.0f;
static float s_volume_db = 0.0f;

/* PSRAM jitter/park ring: full 48 kHz stereo S16 10 ms blocks. The RTSP/UDP
 * task pushes decoded blocks; the dedicated TX pacer task pops them. */
static int16_t *s_ring;
static uint32_t s_ring_cap;
static uint32_t s_ring_head;
static uint32_t s_ring_count;
static SemaphoreHandle_t s_ring_lock;
static TaskHandle_t s_tx_task;
static volatile bool s_tx_running;
static volatile bool s_tx_skip_prime;
static volatile uint32_t s_tx_silence_blocks;
static volatile uint32_t s_tx_ring_underruns;
static EXT_RAM_BSS_ATTR uint8_t s_tx_silence[AP_OUT_BYTES];
static EXT_RAM_BSS_ATTR uint8_t s_tx_i2s[AP_OUT_BYTES];
static EXT_RAM_BSS_ATTR int16_t s_tx_block[AP_RING_BLOCK_SAMPLES];

typedef struct {
    bool used;
    int fd;
    struct sockaddr_in peer;
    uint8_t local_ip[4];
    char rx[AP_RX_CAPACITY];
    size_t rx_len;
    bool owns_session;
} ap_client_t;

static EXT_RAM_BSS_ATTR ap_client_t s_clients[AP_MAX_CLIENTS];
static int s_owner = -1;
static ap_client_t *s_active_client;

static EXT_RAM_BSS_ATTR uint8_t s_udp_pkt[AP_PACKET_CAPACITY];

static EXT_RAM_BSS_ATTR airplay_reorder_slot_t s_reorder_slots[AP_REORDER_SLOTS];
static airplay_reorder_t s_reorder;
static uint8_t *s_reorder_data;
static int s_listen_fd = -1;
static int s_audio_fd = -1;
static int s_control_fd = -1;
static int s_timing_fd = -1;
static uint16_t s_audio_port;
static uint16_t s_control_port;
static uint16_t s_timing_port;
static uint16_t s_remote_control_port;
static uint16_t s_remote_timing_port;

static void ap_log(const char *fmt, ...)
{
    char line[200];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    uart_bridge_logf("%s", line);
}

static void ap_set_error(const char *code, const char *detail)
{
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    const char *ec = code != NULL ? code : "airplay_error";
    const char *ed = detail != NULL ? detail : "";
    (void)snprintf(s_error_code, sizeof(s_error_code), "%s", ec);
    (void)snprintf(s_error_detail, sizeof(s_error_detail), "%s", ed);
    s_state = AIRPLAY_STATE_ERROR;
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    ap_log("AIRPLAY: error=%s detail=%s", ec, ed);
}

static void ap_clear_error(void)
{
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    s_error_code[0] = '\0';
    s_error_detail[0] = '\0';
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
}

static void ap_report_error_once(const char *code, const char *detail)
{
    bool duplicate = false;
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    duplicate = strcmp(s_error_last_code, code != NULL ? code : "") == 0;
    if (!duplicate) {
        (void)snprintf(s_error_last_code, sizeof(s_error_last_code), "%s",
                       code != NULL ? code : "");
    }
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    if (!duplicate) ap_set_error(code, detail);
}

/* ---- mbedTLS RSA helpers ---------------------------------------------- */
static int ap_rsa_prepare(mbedtls_pk_context *pk, mbedtls_ctr_drbg_context *drbg,
                          mbedtls_entropy_context *entropy, mbedtls_rsa_context **rsa)
{
    mbedtls_pk_init(pk);
    mbedtls_ctr_drbg_init(drbg);
    mbedtls_entropy_init(entropy);
    *rsa = NULL;
    int rc = mbedtls_ctr_drbg_seed(drbg, mbedtls_entropy_func, entropy,
                                   (const unsigned char *)"yankivo-airplay", 15U);
    if (rc == 0) {
        rc = mbedtls_pk_parse_key(pk, kAirplayRsaKeyDer, sizeof(kAirplayRsaKeyDer),
                                  NULL, 0U, mbedtls_ctr_drbg_random, drbg);
    }
    if (rc == 0 && mbedtls_pk_get_type(pk) == MBEDTLS_PK_RSA) {
        *rsa = mbedtls_pk_rsa(*pk);
    } else if (rc == 0) {
        rc = MBEDTLS_ERR_PK_TYPE_MISMATCH;
    }
    return rc;
}

static void ap_rsa_free(mbedtls_pk_context *pk, mbedtls_ctr_drbg_context *drbg,
                        mbedtls_entropy_context *entropy)
{
    mbedtls_pk_free(pk);
    mbedtls_ctr_drbg_free(drbg);
    mbedtls_entropy_free(entropy);
}

/* Raw PKCS#1 v1.5 type-1 signature over an already challenge-padded message
 * (same semantics as shairport-sync's EVP_PKEY_sign with RSA_PKCS1_PADDING). */
static int ap_rsa_sign_message(const uint8_t *msg, size_t msg_len,
                               uint8_t out[256], size_t *out_len)
{
    mbedtls_pk_context pk;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context entropy;
    mbedtls_rsa_context *rsa = NULL;
    uint8_t padded[256];
    int rc = ap_rsa_prepare(&pk, &drbg, &entropy, &rsa);
    if (rc == 0 && rsa != NULL) {
        const size_t key_len = mbedtls_rsa_get_len(rsa);
        if (key_len <= sizeof(padded) && msg_len + 11U <= key_len) {
            const size_t pad = key_len - msg_len - 3U;
            padded[0] = 0x00;
            padded[1] = 0x01;
            memset(padded + 2U, 0xff, pad);
            padded[2U + pad] = 0x00;
            memcpy(padded + 3U + pad, msg, msg_len);
            rc = mbedtls_rsa_private(rsa, mbedtls_ctr_drbg_random, &drbg,
                                     padded, out);
            if (rc == 0) *out_len = key_len;
        } else {
            rc = MBEDTLS_ERR_RSA_BAD_INPUT_DATA;
        }
    }
    ap_rsa_free(&pk, &drbg, &entropy);
    return rc;
}

static int ap_rsa_decrypt_oaep(const uint8_t *input, uint8_t out[256],
                               size_t *out_len)
{
    mbedtls_pk_context pk;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context entropy;
    mbedtls_rsa_context *rsa = NULL;
    int rc = ap_rsa_prepare(&pk, &drbg, &entropy, &rsa);
    if (rc == 0 && rsa != NULL) {
        rc = mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA1);
        if (rc == 0) {
            *out_len = 256U;
            rc = mbedtls_rsa_pkcs1_decrypt(rsa, mbedtls_ctr_drbg_random, &drbg,
                                           out_len, input, out, 256U);
        }
    }
    ap_rsa_free(&pk, &drbg, &entropy);
    return rc;
}

static bool ap_challenge_response(const char *req_head, const uint8_t ip[4],
                                  char *out, size_t out_size)
{
    size_t len = 0U;
    const char *b64 = airplay_header_get(req_head, "Apple-Challenge", &len);
    if (b64 == NULL || len == 0U) return false;
    uint8_t challenge[32];
    const int n = airplay_b64_decode(b64, len, challenge, sizeof(challenge));
    if (n <= 0 || n > 16) return false;
    uint8_t input[48];
    const size_t input_len = airplay_challenge_input(challenge, (size_t)n, ip,
                                                     s_mac, input);
    static uint8_t sig[256];
    size_t sig_len = 0U;
    if (ap_rsa_sign_message(input, input_len, sig, &sig_len) != 0 ||
        sig_len == 0U) {
        ap_log("AIRPLAY: Apple-Challenge signing failed");
        return false;
    }
    char enc[512];
    size_t enc_len = airplay_b64_encode(sig, sig_len, enc, sizeof(enc));
    if (enc_len == 0U) return false;
    /* Strip base64 padding as RAOP responses do not carry it. */
    while (enc_len > 0U && enc[enc_len - 1U] == '=') enc_len -= 1U;
    enc[enc_len] = '\0';
    if (enc_len >= out_size) return false;
    (void)snprintf(out, out_size, "%s", enc);
    return true;
}

/* ---- audio stream helpers ---------------------------------------------- */
static void ap_stream_close(void)
{
    if (s_stream.alac != NULL) {
        alac_free(s_stream.alac);
        s_stream.alac = NULL;
    }
    free(s_stream.pcm);
    s_stream.pcm = NULL;
    s_stream.pcm_capacity = 0U;
    if (s_stream.aes_ready) {
        mbedtls_aes_free(&s_stream.aes);
        s_stream.aes_ready = false;
    }
    memset(&s_stream, 0, sizeof(s_stream));
}

static void ap_ring_free(void)
{
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    if (s_ring != NULL) heap_caps_free(s_ring);
    s_ring = NULL;
    s_ring_cap = 0U;
    s_ring_head = 0U;
    s_ring_count = 0U;
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
}

static bool ap_ring_ensure(void)
{
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    bool ok = true;
    if (s_ring == NULL) {
        const size_t bytes = (size_t)AP_RING_BLOCKS * AP_RING_BLOCK_BYTES;
        s_ring = (int16_t *)memory_plan_alloc(bytes, MEMORY_PLAN_PSRAM_ONLY);
        if (s_ring == NULL) {
            ok = false;
        } else {
            s_ring_cap = AP_RING_BLOCKS;
            s_ring_head = 0U;
            s_ring_count = 0U;
        }
    }
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
    return ok;
}

static void ap_ring_reset(void)
{
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    s_ring_head = 0U;
    s_ring_count = 0U;
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
}

static uint32_t ap_ring_count(void)
{
    uint32_t count = 0U;
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    count = s_ring_count;
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
    return count;
}

static void ap_ring_push(const int16_t *block)
{
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    if (s_ring != NULL) {
        if (s_ring_count >= s_ring_cap) {
            /* Drop the oldest block so newly arriving audio stays current. */
            s_ring_head = (s_ring_head + 1U) % s_ring_cap;
            s_ring_count -= 1U;
        }
        const uint32_t tail = (s_ring_head + s_ring_count) % s_ring_cap;
        memcpy(s_ring + (size_t)tail * AP_RING_BLOCK_SAMPLES, block,
               AP_RING_BLOCK_BYTES);
        s_ring_count += 1U;
    }
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
}

static bool ap_ring_pop(int16_t *block)
{
    bool got = false;
    if (s_ring_lock != NULL) (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    if (s_ring != NULL && s_ring_count > 0U) {
        memcpy(block, s_ring + (size_t)s_ring_head * AP_RING_BLOCK_SAMPLES,
               AP_RING_BLOCK_BYTES);
        s_ring_head = (s_ring_head + 1U) % s_ring_cap;
        s_ring_count -= 1U;
        got = true;
    }
    if (s_ring_lock != NULL) (void)xSemaphoreGive(s_ring_lock);
    return got;
}

static void ap_close_udp(void)
{
    if (s_audio_fd >= 0) { close(s_audio_fd); s_audio_fd = -1; }
    if (s_control_fd >= 0) { close(s_control_fd); s_control_fd = -1; }
    if (s_timing_fd >= 0) { close(s_timing_fd); s_timing_fd = -1; }
    s_audio_port = 0U;
    s_control_port = 0U;
    s_timing_port = 0U;
    s_remote_control_port = 0U;
    s_remote_timing_port = 0U;
}

static int ap_open_udp(uint16_t *port_out)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return -1;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    socklen_t len = sizeof(addr);
    if (getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
        close(fd);
        return -1;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    *port_out = ntohs(addr.sin_port);
    return fd;
}

static bool ap_stream_prepare(const airplay_sdp_t *sdp)
{
    ap_stream_close();
    s_stream.sdp = *sdp;
    s_stream.sample_rate = sdp->sample_rate != 0U ? sdp->sample_rate : 44100U;
    s_stream.channels = sdp->channels != 0U ? sdp->channels : 2U;
    s_stream.bit_depth = sdp->bit_depth != 0U ? sdp->bit_depth : 16U;
    s_stream.frames_per_packet = sdp->frames_per_packet != 0U
        ? sdp->frames_per_packet : 352U;
    if ((s_stream.sample_rate != 44100U && s_stream.sample_rate != 48000U) ||
        s_stream.channels < 1U || s_stream.channels > 2U ||
        s_stream.bit_depth != 16U ||
        s_stream.frames_per_packet == 0U || s_stream.frames_per_packet > 4096U) {
        ap_set_error("unsupported_format",
                     "only 44.1/48 kHz 16-bit mono/stereo ALAC or L16 is supported");
        ap_stream_close();
        return false;
    }
    if (sdp->has_aesiv != sdp->has_rsa_key) {
        ap_set_error("unsupported_format",
                     "incomplete AirPlay encryption parameters");
        ap_stream_close();
        return false;
    }
    size_t pcm_bytes = (size_t)s_stream.frames_per_packet *
                       s_stream.channels * 2U;
    if (pcm_bytes < AP_PACKET_CAPACITY) pcm_bytes = AP_PACKET_CAPACITY;
    s_stream.pcm_capacity = pcm_bytes;
    s_stream.pcm = (uint8_t *)memory_plan_alloc(s_stream.pcm_capacity,
                                                MEMORY_PLAN_PSRAM_PREFERRED);
    if (s_stream.pcm == NULL) {
        ap_set_error("memory", "audio decoder buffer allocation failed");
        ap_stream_close();
        return false;
    }
    if (sdp->encrypted) {
        uint8_t rsa[512];
        const int rsa_len = airplay_b64_decode(sdp->rsa_key,
                                               strlen(sdp->rsa_key),
                                               rsa, sizeof(rsa));
        uint8_t key[256];
        size_t key_len = 0U;
        if (rsa_len != 256 ||
            ap_rsa_decrypt_oaep(rsa, key, &key_len) != 0 || key_len != 16U) {
            ap_set_error("encryption_key",
                         "sender session key could not be decrypted (RSA/certificate mismatch)");
            ap_stream_close();
            return false;
        }
        memcpy(s_stream.aes_key, key, 16U);
        mbedtls_aes_init(&s_stream.aes);
        if (mbedtls_aes_setkey_dec(&s_stream.aes, s_stream.aes_key, 128U) != 0) {
            ap_set_error("encryption_key", "AES key setup failed");
            ap_stream_close();
            return false;
        }
        s_stream.aes_ready = true;
        s_encrypted = true;
    } else {
        s_encrypted = false;
    }
    if (sdp->alac && !sdp->pcm_l16) {
        s_stream.alac = alac_create((int)s_stream.bit_depth,
                                    (int)s_stream.channels);
        if (s_stream.alac == NULL) {
            ap_set_error("decoder", "ALAC decoder allocation failed");
            ap_stream_close();
            return false;
        }
        alac_file *a = s_stream.alac;
        a->setinfo_max_samples_per_frame = s_stream.frames_per_packet;
        a->setinfo_7a = (uint8_t)sdp->fmtp[2];
        a->setinfo_sample_size = (uint8_t)s_stream.bit_depth;
        a->setinfo_rice_historymult = (uint8_t)sdp->fmtp[4];
        a->setinfo_rice_initialhistory = (uint8_t)sdp->fmtp[5];
        a->setinfo_rice_kmodifier = (uint8_t)sdp->fmtp[6];
        a->setinfo_7f = (uint8_t)sdp->fmtp[7];
        a->setinfo_80 = (uint16_t)sdp->fmtp[8];
        a->setinfo_82 = (uint32_t)sdp->fmtp[9];
        a->setinfo_86 = (uint32_t)sdp->fmtp[10];
        a->setinfo_8a_rate = (uint32_t)sdp->fmtp[11];
        alac_allocate_buffers(a);
        if (a->outputsamples_buffer_a == NULL ||
            a->outputsamples_buffer_b == NULL ||
            a->predicterror_buffer_a == NULL ||
            a->predicterror_buffer_b == NULL ||
            a->uncompressed_bytes_buffer_a == NULL ||
            a->uncompressed_bytes_buffer_b == NULL) {
            ap_set_error("memory", "ALAC decoder buffers unavailable");
            ap_stream_close();
            return false;
        }
    }
    s_stream.out_frames = 0U;
    s_stream.resample_acc = 0U;
    s_stream.valid = true;
    /* Pre-allocate the PSRAM jitter ring at ANNOUNCE so the first UDP audio
     * packet after RECORD cannot race a lazily allocated ring. */
    (void)ap_ring_ensure();
    return true;
}

static bool ap_write_i2s_block(const int16_t *frames)
{
    uint32_t *out = (uint32_t *)s_tx_i2s;
    for (size_t i = 0U; i < AP_RING_BLOCK_SAMPLES; ++i) {
        out[i] = (uint32_t)(int32_t)frames[i] << 16;
    }
    return audio_airplay_write_pcm(s_tx_i2s, AP_OUT_BYTES) == ESP_OK;
}

/* Dedicated real-time pacer: pops decoded 48 kHz blocks from the PSRAM ring
 * and performs the blocking I2S writes. The RTSP/UDP task never blocks on I2S,
 * so incoming UDP audio is drained promptly and the ring absorbs Wi-Fi/UDP
 * jitter instead of dropping packets (which previously produced choppy audio).
 * When the ring is momentarily empty it writes silence rather than starving
 * the TX DMA engine. */
static void ap_tx_task(void *argument)
{
    (void)argument;
    ap_log("AIRPLAY: TX pacer start core=%d", xPortGetCoreID());
    bool primed = false;
    int64_t prime_start = 0;
    while (s_running && s_tx_running) {
        if (!s_audio_started || s_parked) {
            primed = false;
            prime_start = 0;
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        if (!primed) {
            if (s_tx_skip_prime) {
                primed = true;
                s_tx_skip_prime = false;
            } else {
                if (prime_start == 0) prime_start = esp_timer_get_time();
                if (ap_ring_count() < AP_TX_PRIME_BLOCKS &&
                    (esp_timer_get_time() - prime_start) < 1500000) {
                    vTaskDelay(pdMS_TO_TICKS(1));
                    continue;
                }
                primed = true;
            }
        }
        if (ap_ring_pop(s_tx_block)) {
            if (!ap_write_i2s_block(s_tx_block)) {
                s_audio_failed = true;
                vTaskDelay(pdMS_TO_TICKS(5));
            }
            continue;
        }
        /* Ring underrun: keep the I2S clock/DMA alive with silence. */
        s_tx_ring_underruns += 1U;
        s_tx_silence_blocks += 1U;
        if (!ap_write_i2s_block((const int16_t *)s_tx_silence)) {
            s_audio_failed = true;
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    ap_log("AIRPLAY: TX pacer exit");
    s_tx_task = NULL;
    vTaskDelete(NULL);
}

static void ap_stop_tx_task(void)
{
    s_tx_running = false;
    for (unsigned i = 0U; i < 400U && s_tx_task != NULL; ++i) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

static bool ap_start_tx_task(void)
{
    /* A previous task handle may still be unwinding after a stop/pause/park:
     * wait for it before creating the new pacer so two tasks never write TX. */
    for (unsigned i = 0U; i < 400U && s_tx_task != NULL; ++i) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (s_tx_task != NULL) {
        ap_log("AIRPLAY: TX pacer task still busy");
        return false;
    }
    s_tx_running = true;
    if (xTaskCreatePinnedToCore(ap_tx_task, "airplay_tx", AP_TX_TASK_STACK,
                                NULL, AP_TX_TASK_PRIO, &s_tx_task,
                                AP_TX_TASK_CORE) != pdPASS) {
        s_tx_task = NULL;
        s_tx_running = false;
        ap_log("AIRPLAY: TX pacer task create failed");
        return false;
    }
    return true;
}

static bool ap_output_block(void)
{
    if (s_stream.out_frames == 0U) return true;
    if (s_stream.out_frames < AP_OUT_FRAMES) {
        memset(s_stream.out + s_stream.out_frames * 2U, 0,
               (AP_OUT_FRAMES - s_stream.out_frames) * 4U);
    }
    s_stream.out_frames = 0U;
    /* Decoded 48 kHz stereo 10 ms blocks always enter the jitter ring; the
     * TX pacer task owns I2S writes. */
    ap_ring_push(s_stream.out);
    return true;
}

static bool ap_emit_frame(int16_t left, int16_t right)
{
    int32_t l = (int32_t)((float)left * s_gain);
    int32_t r = (int32_t)((float)right * s_gain);
    if (l > 32767) l = 32767;
    if (l < -32768) l = -32768;
    if (r > 32767) r = 32767;
    if (r < -32768) r = -32768;
    s_stream.out[s_stream.out_frames * 2U] = (int16_t)l;
    s_stream.out[s_stream.out_frames * 2U + 1U] = (int16_t)r;
    s_stream.out_frames += 1U;
    if (s_stream.out_frames < AP_OUT_FRAMES) return true;
    return ap_output_block();
}

static bool ap_push_resampled(int16_t left, int16_t right)
{
    s_stream.resample_acc += AP_OUTPUT_RATE;
    while (s_stream.resample_acc >= s_stream.sample_rate) {
        s_stream.resample_acc -= s_stream.sample_rate;
        if (!ap_emit_frame(left, right)) return false;
    }
    return true;
}

/* Decode one RAOP payload (already AES-decrypted if needed) into the PSRAM
 * playback ring. Sequence ordering and resend recovery happen before this. */
static void ap_decode_audio_payload(const uint8_t *payload, size_t data_len)
{
    const uint8_t *data = payload;
    if (s_stream.aes_ready) {
        const size_t aeslen = data_len & ~(size_t)0x0fU;
        memcpy(s_stream.raw, data, data_len);
        if (aeslen > 0U) {
            uint8_t iv[16];
            memcpy(iv, s_stream.sdp.aesiv, sizeof(iv));
            (void)mbedtls_aes_crypt_cbc(&s_stream.aes, MBEDTLS_AES_DECRYPT,
                                        aeslen, iv, s_stream.raw, s_stream.raw);
        }
        data = s_stream.raw;
    }

    if (s_stream.sdp.pcm_l16) {
        const size_t frame_bytes = (size_t)s_stream.channels * 2U;
        const size_t frames = data_len / frame_bytes;
        s_frames_decoded += (uint32_t)frames;
        for (size_t i = 0U; i < frames; ++i) {
            const uint8_t *f = data + i * frame_bytes;
            const int16_t s0 = (int16_t)(((uint16_t)f[0] << 8) | f[1]);
            const int16_t s1 = s_stream.channels == 2U
                ? (int16_t)(((uint16_t)f[2] << 8) | f[3]) : s0;
            if (!ap_push_resampled(s0, s1)) {
                s_audio_failed = true;
                return;
            }
        }
        return;
    }

    if (s_stream.alac != NULL) {
        int out_size = (int)s_stream.pcm_capacity;
        alac_decode_frame(s_stream.alac, (unsigned char *)data, s_stream.pcm,
                          &out_size);
        if (out_size <= 0) return;
        const size_t frame_bytes = (size_t)s_stream.channels * 2U;
        const size_t frames = (size_t)out_size / frame_bytes;
        s_frames_decoded += (uint32_t)frames;
        const int16_t *samples = (const int16_t *)s_stream.pcm;
        for (size_t i = 0U; i < frames; ++i) {
            const int16_t s0 = samples[i * s_stream.channels];
            const int16_t s1 = s_stream.channels == 2U
                ? samples[i * s_stream.channels + 1U] : s0;
            if (!ap_push_resampled(s0, s1)) {
                s_audio_failed = true;
                return;
            }
        }
    }
}

/* ---- RAOP reorder instance glue --------------------------------------- */
static void ap_reorder_emit_cb(void *ctx, const uint8_t *payload, size_t len)
{
    (void)ctx;
    ap_decode_audio_payload(payload, len);
}

static void ap_reorder_request_cb(void *ctx, uint16_t first, uint16_t count)
{
    (void)ctx;
    if (s_control_fd < 0 || s_remote_control_port == 0U || s_remote_ip == 0U) {
        return;
    }
    uint8_t req[8];
    if (airplay_resend_request_build(first, count, req) != 8U) return;
    struct sockaddr_in remote;
    memset(&remote, 0, sizeof(remote));
    remote.sin_family = AF_INET;
    remote.sin_addr.s_addr = s_remote_ip;
    remote.sin_port = htons(s_remote_control_port);
    const int sent = sendto(s_control_fd, req, sizeof(req), 0,
                            (struct sockaddr *)&remote, sizeof(remote));
    if (sent == (int)sizeof(req)) s_resend_requests += 1U;
}

static void ap_reorder_sync_stats(void)
{
    s_resend_packets = s_reorder.resend_packets;
    s_packets_duplicate = s_reorder.duplicate_packets;
    s_packets_skipped = s_reorder.skipped_packets;
    s_seq_skips = s_reorder.skip_events;
    s_reorder_wrap_drops = s_reorder.wrap_drops;
    s_reorder_clears = s_reorder.jump_events;
    s_packets_cleared = s_reorder.cleared_packets;
}

static bool ap_reorder_ensure(void)
{
    if (s_reorder_data == NULL) {
        s_reorder_data = (uint8_t *)memory_plan_alloc(
            (size_t)AP_REORDER_SLOTS * AP_PACKET_CAPACITY,
            MEMORY_PLAN_PSRAM_ONLY);
        if (s_reorder_data == NULL) {
            ap_log("AIRPLAY: reorder buffer allocation failed");
            return false;
        }
    }
    airplay_reorder_init(&s_reorder, s_reorder_slots, s_reorder_data,
                         AP_REORDER_SLOTS, AP_PACKET_CAPACITY);
    s_reorder.wait_us = AP_REORDER_WAIT_US;
    s_reorder.retry_us = AP_REORDER_RETRY_US;
    s_reorder.giveup_us = AP_REORDER_GIVEUP_US;
    s_reorder.request_budget = AP_REORDER_REQUEST_BUDGET;
    ap_reorder_sync_stats();
    return true;
}

static void ap_reorder_free(void)
{
    if (s_reorder_data != NULL) {
        heap_caps_free(s_reorder_data);
        s_reorder_data = NULL;
    }
    airplay_reorder_reset(&s_reorder);
}

static void ap_reorder_tick(void)
{
    if (s_reorder_data == NULL) return;
    (void)airplay_reorder_tick(&s_reorder, esp_timer_get_time(),
                               ap_reorder_request_cb, NULL,
                               ap_reorder_emit_cb, NULL);
    ap_reorder_sync_stats();
}

/* Parses one UDP audio packet (regular RTP or a resend wrapper) and hands its
 * payload to the reorder buffer. Returns false if the packet was invalid. */
static bool ap_process_audio_packet(const uint8_t *pkt, size_t len)
{
    if (!s_stream.valid) return false;
    const uint8_t *p = pkt;
    size_t plen = len;
    bool resend = false;
    if (plen >= 2U && (pkt[1] & 0x7fU) == 0x56U) {
        /* Classic RAOP resend wrapper (0x56 in audio, 0xd6 = 0x80|0x56 on
         * the control path): 4-byte type header before RTP. */
        if (plen < 16U) return false;
        p += 4;
        plen -= 4U;
        resend = true;
    }
    airplay_rtp_t rtp;
    if (!airplay_rtp_parse(p, plen, &rtp)) return false;
    const uint8_t type = (uint8_t)(rtp.packet_type & 0x7fU);
    if (type != 0x60U) return false;
    if (rtp.payload_len == 0U || rtp.payload_len >= AP_PACKET_CAPACITY) {
        return false;
    }
    s_packets_received += 1U;
    if (s_reorder_data == NULL) {
        ap_decode_audio_payload(rtp.payload, rtp.payload_len);
        return true;
    }
    if (s_reorder.slots == NULL || s_reorder.data != s_reorder_data) {
        (void)ap_reorder_ensure();
    }
    airplay_reorder_push(&s_reorder, rtp.seq, rtp.payload, rtp.payload_len,
                         resend, esp_timer_get_time(),
                         ap_reorder_emit_cb, NULL);
    ap_reorder_sync_stats();
    return true;
}

/* ---- UDP handlers ------------------------------------------------------ */
static int64_t s_rx_last_us;
static uint32_t s_rx_max_gap_us;
static uint32_t s_rx_max_proc_us;
static uint32_t s_rx_loops;
static volatile uint32_t s_sel_max_us;

static void ap_read_audio_udp(void)
{
    /* `pkt` is a pointer: `sizeof(pkt)` was the pointer size (4 bytes on
     * ESP32), so every RTP packet was truncated below the 12-byte header and
     * silently dropped by ap_process_audio_packet() -> rtp_parse. Use the
     * buffer capacity explicitly. */
    uint8_t *pkt = s_udp_pkt;
    const size_t cap = sizeof(s_udp_pkt);
    for (unsigned n = 0U; n < 16U; ++n) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        const int64_t now = esp_timer_get_time();
        const int got = recvfrom(s_audio_fd, pkt, cap, 0,
                                 (struct sockaddr *)&from, &from_len);
        if (got <= 0) break;
        if (s_rx_last_us != 0 && now > s_rx_last_us) {
            const uint32_t gap = (uint32_t)(now - s_rx_last_us);
            if (gap > s_rx_max_gap_us && gap < 1000000U) s_rx_max_gap_us = gap;
        }
        s_rx_last_us = now;
        s_rx_loops++;
        const int64_t proc_start = esp_timer_get_time();
        if (!ap_process_audio_packet(pkt, (size_t)got)) s_packets_ignored += 1U;
        const uint32_t proc_us = (uint32_t)(esp_timer_get_time() - proc_start);
        if (proc_us > s_rx_max_proc_us) s_rx_max_proc_us = proc_us;
    }
}

static void ap_read_control_udp(void)
{
    uint8_t pkt[AP_PACKET_CAPACITY];
    for (;;) {
        const int got = recv(s_control_fd, pkt, sizeof(pkt), 0);
        if (got <= 0) break;
        airplay_sync_t sync;
        if (airplay_control_parse_sync(pkt, (size_t)got, &sync)) {
            s_last_sync_rtptime = sync.rtp_timestamp;
            continue;
        }
        /* Some senders deliver retransmitted audio on the control path
         * (type 0xd6 wrapper); route it through the same reorder buffer. */
        if (got >= 16 && (pkt[0] & 0xc0U) == 0x80U &&
            (pkt[1] & 0x7fU) == 0x56U) {
            (void)ap_process_audio_packet(pkt, (size_t)got);
        }
    }
}

static void ap_ntp_now(uint8_t out[8])
{
    const uint64_t us = (uint64_t)esp_timer_get_time();
    const uint32_t seconds = (uint32_t)(AP_NTP_UNIX_OFFSET + us / 1000000ULL);
    const uint32_t frac = (uint32_t)(((us % 1000000ULL) << 32) / 1000000ULL);
    out[0] = (uint8_t)(seconds >> 24);
    out[1] = (uint8_t)(seconds >> 16);
    out[2] = (uint8_t)(seconds >> 8);
    out[3] = (uint8_t)seconds;
    out[4] = (uint8_t)(frac >> 24);
    out[5] = (uint8_t)(frac >> 16);
    out[6] = (uint8_t)(frac >> 8);
    out[7] = (uint8_t)frac;
}

static void ap_read_timing_udp(void)
{
    uint8_t pkt[128];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        const int got = recvfrom(s_timing_fd, pkt, sizeof(pkt), 0,
                                 (struct sockaddr *)&from, &from_len);
        if (got <= 0) break;
        if (got >= 32 && pkt[0] == 0x80U && pkt[1] == 0xd2U) {
            /* NTP-style timing request from the sender: respond 0xd3 with
             * origin = request transmit and receive/transmit = local clock. */
            uint8_t reply[32];
            memset(reply, 0, sizeof(reply));
            reply[0] = 0x80;
            reply[1] = 0xd3;
            reply[2] = pkt[2];
            reply[3] = pkt[3];
            memcpy(reply + 8, pkt + 24, 8);
            ap_ntp_now(reply + 16);
            ap_ntp_now(reply + 24);
            (void)sendto(s_timing_fd, reply, sizeof(reply), 0,
                         (struct sockaddr *)&from, from_len);
        }
    }
}

/* ---- session/RTSP helpers --------------------------------------------- */
static const char *ap_reason(int code)
{
    switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Request Entity Too Large";
    case 451: return "Parameter Not Understood";
    case 453: return "Not Enough Bandwidth";
    case 456: return "Header Field Not Valid for Resource";
    case 470: return "Connection Authorization Required";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    default: return "Error";
    }
}

static void ap_send_all(int fd, const char *data, size_t len)
{
    size_t sent = 0U;
    const int64_t deadline = esp_timer_get_time() + 1500000;
    while (sent < len) {
        const int n = send(fd, data + sent, len - sent, 0);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (esp_timer_get_time() >= deadline) break;
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
            break;
        }
        sent += (size_t)n;
    }
}

/* Single AirPlay task scratch buffers: keep the task's internal-RAM stack
 * small so wake/AFE model allocation still fits. */
static EXT_RAM_BSS_ATTR char s_resp_head[2048];
static EXT_RAM_BSS_ATTR char s_resp_apple[512];
static EXT_RAM_BSS_ATTR char s_rx_chunk[1024];
static EXT_RAM_BSS_ATTR char s_req_head[AP_HEAD_CAPACITY];
static EXT_RAM_BSS_ATTR char s_req_body[AP_BODY_CAPACITY + 1U];
static EXT_RAM_BSS_ATTR char s_plist[640];

static void ap_send_response(ap_client_t *c, const char *req_head, int code,
                             const char *extra, const char *content_type,
                             const char *body, size_t body_len)
{
    if (c == NULL || c->fd < 0) return;
    char *head = s_resp_head;
    const size_t cap = sizeof(s_resp_head);
    int n = snprintf(head, cap, "RTSP/1.0 %d %s\r\nServer: AirTunes/105.1\r\n",
                     code, ap_reason(code));
    size_t cseq_len = 0U;
    const char *cseq = airplay_header_get(req_head, "CSeq", &cseq_len);
    if (cseq != NULL && cseq_len > 0U && cseq_len < 32U) {
        n += snprintf(head + n, cap - (size_t)n, "CSeq: %.*s\r\n",
                      (int)cseq_len, cseq);
    }
    char *apple = s_resp_apple;
    if (ap_challenge_response(req_head, c->local_ip, apple,
                              sizeof(s_resp_apple))) {
        n += snprintf(head + n, cap - (size_t)n,
                      "Apple-Response: %s\r\n", apple);
    }
    if (extra != NULL && extra[0] != '\0') {
        n += snprintf(head + n, cap - (size_t)n, "%s", extra);
    }
    if (content_type != NULL) {
        n += snprintf(head + n, cap - (size_t)n,
                      "Content-Type: %s\r\nContent-Length: %zu\r\n",
                      content_type, body_len);
    }
    if (n > 0 && (size_t)n + 2U < cap) {
        head[n++] = '\r';
        head[n++] = '\n';
        ap_send_all(c->fd, head, (size_t)n);
    }
    if (body != NULL && body_len > 0U) ap_send_all(c->fd, body, body_len);
}

static void ap_session_stop(bool reset_state)
{
    ap_log("AIRPLAY: session stats packets=%lu ignored=%lu frames=%lu "
           "ring_underruns=%lu resend=%lu resend_req=%lu dup=%lu seq_skips=%lu "
           "skipped=%lu wrap_drops=%lu clears=%lu cleared=%lu "
           "int_min_free=%lu int_largest=%lu "
           "rx_max_gap_us=%lu sel_max_us=%lu proc_max_us=%lu",
           (unsigned long)s_packets_received, (unsigned long)s_packets_ignored,
           (unsigned long)s_frames_decoded,
           (unsigned long)s_tx_ring_underruns,
           (unsigned long)s_resend_packets,
           (unsigned long)s_resend_requests,
           (unsigned long)s_packets_duplicate,
           (unsigned long)s_seq_skips,
           (unsigned long)s_packets_skipped,
           (unsigned long)s_reorder_wrap_drops,
           (unsigned long)s_reorder_clears,
           (unsigned long)s_packets_cleared,
           (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned long)s_rx_max_gap_us,
           (unsigned long)s_sel_max_us,
           (unsigned long)s_rx_max_proc_us);
    s_resend_requests = 0U;
    s_rx_last_us = 0;
    s_rx_max_gap_us = 0U;
    s_rx_max_proc_us = 0U;
    s_sel_max_us = 0U;
    s_rx_loops = 0U;
    ap_reorder_free();
    ap_stop_tx_task();
    if (s_audio_started) {
        (void)audio_airplay_session_stop();
        s_audio_started = false;
    }
    s_tx_skip_prime = false;
    s_tx_silence_blocks = 0U;
    s_tx_ring_underruns = 0U;
    ap_close_udp();
    ap_stream_close();
    ap_ring_free();
    s_parked = false;
    s_park_requested = false;
    s_resume_requested = false;
    s_parked_resume_pending = false;
    s_audio_failed = false;
    s_encrypted = false;
    s_session_active = false;
    if (s_task != NULL) vTaskPrioritySet(s_task, AP_RTSP_TASK_IDLE_PRIO);
    s_sample_rate = 0U;
    s_channels = 0U;
    s_remote_ip = 0U;
    if (s_timing_task != NULL) {
        const int64_t wait_start = esp_timer_get_time();
        while (s_timing_task != NULL &&
               (esp_timer_get_time() - wait_start) < 500000) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
    }
    if (s_owner >= 0 && s_owner < AP_MAX_CLIENTS) {
        s_clients[s_owner].owns_session = false;
    }
    s_owner = -1;
    if (reset_state) {
        if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_state != AIRPLAY_STATE_ERROR) s_state = AIRPLAY_STATE_IDLE;
        if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    }
}

static bool ap_start_audio_session(void)
{
    for (unsigned attempt = 0U; attempt < AP_AUDIO_START_ATTEMPTS; ++attempt) {
        if (!s_running || s_end_session_requested || s_park_requested) return false;
        if (!audio_is_ready()) return false;
        if (audio_airplay_session_start() == ESP_OK) return true;
        vTaskDelay(pdMS_TO_TICKS(AP_AUDIO_START_DELAY_MS));
    }
    return false;
}

static void ap_client_drop(ap_client_t *c)
{
    if (c == NULL) return;
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
    const bool was_owner = c->owns_session;
    c->used = false;
    c->owns_session = false;
    c->rx_len = 0U;
    if (was_owner) {
        if (s_active_client == c) s_active_client = NULL;
        ap_session_stop(true);
        ap_log("AIRPLAY: sender disconnected; session ended");
    }
    if (s_active_client == c) s_active_client = NULL;
}

static void ap_reset_playback(void)
{
    if (s_stream.valid) {
        s_stream.out_frames = 0U;
        s_stream.resample_acc = 0U;
    }
    if (s_reorder_data != NULL) airplay_reorder_reset(&s_reorder);
    ap_ring_reset();
}

static bool ap_park_now(void)
{
    /* Stop the TX pacer and release the audio session BEFORE publishing
     * s_parked: airplay_park() waits on that flag and the caller immediately
     * plays the wake chime / opens capture, which must not race an AirPlay
     * write still owning the speaker (WAKE-TONE start error=259). */
    ap_stop_tx_task();
    if (s_audio_started) {
        (void)audio_airplay_session_stop();
        s_audio_started = false;
    }
    if (s_stream.out_frames > 0U) {
        (void)ap_output_block();
    }
    if (!ap_ring_ensure()) {
        ap_log("AIRPLAY: park buffer allocation failed; audio not buffered");
    }
    s_parked = true;
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = AIRPLAY_STATE_PAUSED;
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    ap_log("AIRPLAY: parked state=paused buffered_blocks=%u",
           (unsigned)ap_ring_count());
    return true;
}

static bool ap_resume_now(void)
{
    if (!s_parked) return true;
    if (!s_session_active || !s_stream.valid) {
        s_parked = false;
        if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_state == AIRPLAY_STATE_PAUSED) s_state = AIRPLAY_STATE_IDLE;
        if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
        return true;
    }
    if (!s_audio_started) {
        if (!ap_start_audio_session()) {
            ap_log("AIRPLAY: resume audio session unavailable; retrying");
            return false;
        }
        s_audio_started = true;
    }
    s_tx_skip_prime = true;
    if (!s_tx_task) ap_start_tx_task();
    s_parked = false;
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = AIRPLAY_STATE_PLAYING;
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    ap_log("AIRPLAY: resumed state=playing buffered_blocks=%u",
           (unsigned)ap_ring_count());
    return true;
}

static void ap_timing_task(void *argument)
{
    const uint16_t port = (uint16_t)(uintptr_t)argument;
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        s_timing_ready = false;
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in remote;
    memset(&remote, 0, sizeof(remote));
    remote.sin_family = AF_INET;
    remote.sin_addr.s_addr = s_remote_ip;
    remote.sin_port = htons(port);
    uint8_t req[32];
    uint64_t next_send = (uint64_t)esp_timer_get_time();
    unsigned sent = 0U;
    while (s_running && s_session_active) {
        const uint64_t now = (uint64_t)esp_timer_get_time();
        if (now >= next_send) {
            memset(req, 0, sizeof(req));
            req[0] = 0x80U;
            req[1] = 0xd2U;
            req[2] = 0U;
            req[3] = 0x07U;
            s_timing_seq = (uint16_t)(s_timing_seq + 1U);
            (void)s_timing_seq;
            uint8_t ntp[8];
            ap_ntp_now(ntp);
            memcpy(req + 24, ntp, 8U);
            (void)sendto(fd, req, sizeof(req), 0,
                         (struct sockaddr *)&remote, sizeof(remote));
            sent += 1U;
            next_send = now + (sent <= 3U ? 300000ULL : 3000000ULL);
        }
        uint8_t pkt[128];
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        const int got = recvfrom(fd, pkt, sizeof(pkt), MSG_DONTWAIT,
                                 (struct sockaddr *)&from, &from_len);
        if (got >= 32 && pkt[0] == 0x80U && pkt[1] == 0xd3U) {
            airplay_timing_reply_t reply;
            if (airplay_timing_parse_reply(pkt, (size_t)got, &reply)) {
                s_timing_sent += 1U;
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    s_timing_ready = false;
    close(fd);
    s_timing_task = NULL;
    vTaskDelete(NULL);
}

static void ap_handle_pending(void)
{
    if (s_end_session_requested) {
        s_end_session_requested = false;
        for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
            if (s_clients[i].used && s_clients[i].owns_session) {
                ap_client_drop(&s_clients[i]);
            }
        }
        if (s_session_active || s_audio_started) ap_session_stop(true);
    }
    if (s_audio_failed) {
        s_audio_failed = false;
        ap_stop_tx_task();
        if (s_audio_started) {
            (void)audio_airplay_session_stop();
            s_audio_started = false;
        }
        if (!s_parked && s_state != AIRPLAY_STATE_ERROR) {
            ap_set_error("audio_failed", "Voice HAT playback write failed");
        }
    }
    if (s_park_requested && !s_parked) {
        s_park_requested = false;
        (void)ap_park_now();
    }
    if (s_resume_requested) {
        s_resume_requested = false;
        (void)ap_resume_now();
    }
    /* A pending resume that failed (audio still busy) is retried here. */
    if (s_parked && s_parked_resume_pending) {
        if (ap_resume_now()) s_parked_resume_pending = false;
    }
}

static const char kAirplayPublic[] =
    "Public: ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, "
    "GET_PARAMETER, SET_PARAMETER\r\n";

static bool ap_parse_u16_after(const char *text, const char *key, uint16_t *out)
{
    const char *p = strstr(text, key);
    if (p == NULL) return false;
    p += strlen(key);
    long v = strtol(p, NULL, 10);
    if (v <= 0 || v > 65535) return false;
    *out = (uint16_t)v;
    return true;
}

static bool ap_parse_u32_after(const char *text, const char *key, uint32_t *out)
{
    const char *p = strstr(text, key);
    if (p == NULL) return false;
    p += strlen(key);
    char *end = NULL;
    const unsigned long v = strtoul(p, &end, 10);
    if (end == p) return false;
    *out = (uint32_t)v;
    return true;
}

static int ap_info_plist(char *out, size_t out_size)
{
    return snprintf(out, out_size,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict>"
        "<key>deviceID</key><string>%s</string>"
        "<key>features</key><integer>0</integer>"
        "<key>model</key><string>Yankivo1,1</string>"
        "<key>name</key><string>%s</string>"
        "<key>protovers</key><string>1.0</string>"
        "<key>srcvers</key><string>105.1</string>"
        "<key>vv</key><integer>2</integer>"
        "</dict></plist>\n",
        s_device_id, s_device_name);
}

static void ap_handle_announce(ap_client_t *c, int cidx, const char *head,
                               const char *body, size_t body_len)
{
    (void)head;
    (void)c;
    airplay_sdp_t sdp;
    if (!airplay_sdp_parse(body, body_len, &sdp)) {
        ap_set_error("unsupported_format",
                     "ANNOUNCE SDP has no supported ALAC or L16 audio codec");
        ap_send_response(&s_clients[cidx], head, 456, NULL, NULL, NULL, 0U);
        return;
    }
    /* Stop any previous session (releasing the audio session mutex the
     * AirPlay task holds) before prepare disables the wake listener; the
     * wake task may be waiting for that same mutex. */
    if (s_owner >= 0 && s_owner != cidx) {
        ap_log("AIRPLAY: new sender preempts previous session");
        ap_client_drop(&s_clients[s_owner]);
    }
    if (s_session_active) ap_session_stop(false);
    if (cidx >= 0 && cidx < AP_MAX_CLIENTS) {
        ap_log("AIRPLAY: ANNOUNCE codec=%s rate=%u ch=%u bits=%u enc=%s",
               sdp.pcm_l16 ? "L16" : "ALAC", (unsigned)sdp.sample_rate,
               (unsigned)sdp.channels, (unsigned)sdp.bit_depth,
               sdp.encrypted ? "aes" : "none");
    }
    ap_clear_error();
    /* Prepare/first-session adopts the stream before the voice-turn
     * preemption callback, so that a busy voice turn (which holds the audio
     * lock) can observe the new session as "AirPlay active" and release the
     * audio session instead of deadlocking. */
    if (!ap_stream_prepare(&sdp)) {
        ap_send_response(&s_clients[cidx], head, 456, NULL, NULL, NULL, 0U);
        return;
    }
    s_owner = cidx;
    s_clients[cidx].owns_session = true;
    s_active_client = &s_clients[cidx];
    s_session_active = true;
    if (s_task != NULL) vTaskPrioritySet(s_task, AP_RTSP_TASK_PRIO);
    s_sample_rate = sdp.sample_rate;
    s_channels = sdp.channels;
    s_encrypted = sdp.encrypted;
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = AIRPLAY_STATE_CONNECTING;
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    if (s_callbacks.prepare != NULL) s_callbacks.prepare(s_cb_ctx);
    ap_send_response(&s_clients[cidx], head, 200, "Session: 1\r\n",
                     NULL, NULL, 0U);
}

static void ap_handle_setup(ap_client_t *c, int cidx, const char *head)
{
    (void)c;
    if (s_owner != cidx || !s_session_active || !s_stream.valid) {
        ap_send_response(&s_clients[cidx], head, 451, NULL, NULL, NULL, 0U);
        return;
    }
    size_t len = 0U;
    const char *tr = airplay_header_get(head, "Transport", &len);
    char transport[256];
    if (tr == NULL || len >= sizeof(transport)) {
        ap_send_response(&s_clients[cidx], head, 451, NULL, NULL, NULL, 0U);
        return;
    }
    memcpy(transport, tr, len);
    transport[len] = '\0';
    uint16_t cport = 0U;
    uint16_t tport = 0U;
    if (!ap_parse_u16_after(transport, "control_port=", &cport) ||
        !ap_parse_u16_after(transport, "timing_port=", &tport)) {
        ap_send_response(&s_clients[cidx], head, 451, NULL, NULL, NULL, 0U);
        return;
    }
    if (s_audio_fd < 0) {
        s_audio_fd = ap_open_udp(&s_audio_port);
        if (s_audio_fd < 0) {
            ap_set_error("socket", "UDP audio port allocation failed");
            ap_send_response(&s_clients[cidx], head, 500, NULL, NULL, NULL, 0U);
            return;
        }
    }
    if (s_control_fd < 0) {
        s_control_fd = ap_open_udp(&s_control_port);
        if (s_control_fd < 0) {
            ap_set_error("socket", "UDP control port allocation failed");
            ap_send_response(&s_clients[cidx], head, 500, NULL, NULL, NULL, 0U);
            return;
        }
    }
    if (s_timing_fd < 0) {
        s_timing_fd = ap_open_udp(&s_timing_port);
        if (s_timing_fd < 0) {
            ap_set_error("socket", "UDP timing port allocation failed");
            ap_send_response(&s_clients[cidx], head, 500, NULL, NULL, NULL, 0U);
            return;
        }
    }
    s_remote_control_port = cport;
    s_remote_timing_port = tport;
    s_remote_ip = s_clients[cidx].peer.sin_addr.s_addr;
    if (s_timing_task == NULL) {
        if (xTaskCreatePinnedToCoreWithCaps(ap_timing_task, "airplay_timing",
                                            4096U, (void *)(uintptr_t)tport, 5,
                                            &s_timing_task, AP_RTSP_TASK_CORE,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
            s_timing_ready = true;
        }
    }
    char extra[256];
    (void)snprintf(extra, sizeof(extra),
                   "Transport: RTP/AVP/UDP;unicast;interleaved=0-1;mode=record;"
                   "control_port=%u;timing_port=%u;server_port=%u\r\n"
                   "Session: 1\r\n",
                   (unsigned)s_control_port, (unsigned)s_timing_port,
                   (unsigned)s_audio_port);
    ap_log("AIRPLAY: SETUP remote_control=%u remote_timing=%u audio=%u control=%u timing=%u",
           (unsigned)cport, (unsigned)tport, (unsigned)s_audio_port,
           (unsigned)s_control_port, (unsigned)s_timing_port);
    ap_send_response(&s_clients[cidx], head, 200, extra, NULL, NULL, 0U);
}

static void ap_handle_record(ap_client_t *c, int cidx, const char *head,
                             const char *body, size_t body_len)
{
    (void)c;
    (void)body;
    (void)body_len;
    if (s_owner != cidx || !s_session_active || !s_stream.valid ||
        s_audio_fd < 0) {
        ap_send_response(&s_clients[cidx], head, 451, NULL, NULL, NULL, 0U);
        return;
    }
    if (!s_parked) {
        if (!s_audio_started) {
            if (!ap_start_audio_session()) {
                ap_set_error("audio_busy",
                             "audio speaker is busy with another session");
                ap_send_response(&s_clients[cidx], head, 500, NULL, NULL, NULL, 0U);
                return;
            }
            s_audio_started = true;
        }
        /* Ring/pacer must exist before the sender can stream any UDP audio
         * (the first audio packet may arrive immediately after RECORD). */
        if (!ap_ring_ensure() || s_ring_lock == NULL) {
            ap_log("AIRPLAY: playback ring allocation failed");
        }
        if (!ap_start_tx_task()) {
            ap_set_error("audio_failed", "AirPlay TX pacer task unavailable");
            ap_send_response(&s_clients[cidx], head, 500, NULL, NULL, NULL, 0U);
            return;
        }
        if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
        s_state = AIRPLAY_STATE_PLAYING;
        if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    }
    uint32_t start_rtptime = 0U;
    size_t rtp_len = 0U;
    const char *rtp_info = airplay_header_get(head, "RTP-Info", &rtp_len);
    if (rtp_info != NULL) {
        char info[128];
        if (rtp_len >= sizeof(info)) rtp_len = sizeof(info) - 1U;
        memcpy(info, rtp_info, rtp_len);
        info[rtp_len] = '\0';
        (void)ap_parse_u32_after(info, "rtptime=", &start_rtptime);
    }
    s_last_record_rtptime = start_rtptime;
    s_packets_received = 0U;
    s_packets_ignored = 0U;
    s_frames_decoded = 0U;
    s_resend_requests = 0U;
    (void)ap_reorder_ensure();
    ap_log("AIRPLAY: RECORD state=playing rtptime=%lu",
           (unsigned long)start_rtptime);
    ap_send_response(&s_clients[cidx], head, 200,
                     "Audio-Latency: 11025\r\nSession: 1\r\n", NULL, NULL, 0U);
}

static void ap_handle_set_parameter(ap_client_t *c, int cidx, const char *head,
                                    const char *body, size_t body_len)
{
    (void)c;
    size_t ct_len = 0U;
    const char *ct = airplay_header_get(head, "Content-Type", &ct_len);
    if (ct != NULL && ct_len >= 15U &&
        strncasecmp(ct, "text/parameters", 15U) == 0) {
        char params[512];
        if (body_len >= sizeof(params)) body_len = sizeof(params) - 1U;
        memcpy(params, body, body_len);
        params[body_len] = '\0';
        char *line = params;
        while (line != NULL && *line != '\0') {
            char *eol = strpbrk(line, "\r\n");
            if (eol != NULL) {
                *eol = '\0';
            }
            if (strncmp(line, "volume:", 7U) == 0) {
                const float db = (float)atof(line + 7);
                s_volume_db = db < -30.0f ? -30.0f : (db > 0.0f ? 0.0f : db);
                s_gain = powf(10.0f, s_volume_db / 20.0f);
                ap_log("AIRPLAY: volume_db=%.1f", (double)s_volume_db);
            }
            if (eol == NULL) break;
            line = eol + 1;
            while (*line == '\r' || *line == '\n') ++line;
        }
    }
    ap_send_response(&s_clients[cidx], head, 200, NULL, NULL, NULL, 0U);
}

static void ap_handle_get_parameter(ap_client_t *c, int cidx, const char *head)
{
    (void)c;
    char body[48];
    const int n = snprintf(body, sizeof(body), "volume: %.6f\r\n",
                           (double)s_volume_db);
    if (n <= 0) return;
    ap_send_response(&s_clients[cidx], head, 200, NULL, "text/parameters",
                     body, (size_t)n);
}

static void ap_handle_flush(ap_client_t *c, int cidx, const char *head)
{
    (void)c;
    if (s_owner == cidx) {
        ap_reset_playback();
        ap_log("AIRPLAY: FLUSH buffer cleared");
    }
    ap_send_response(&s_clients[cidx], head, 200, "Session: 1\r\n",
                     NULL, NULL, 0U);
}

static void ap_handle_pause(ap_client_t *c, int cidx, const char *head)
{
    (void)c;
    if (s_owner == cidx && s_session_active) {
        ap_stop_tx_task();
        if (s_audio_started) {
            (void)audio_airplay_session_stop();
            s_audio_started = false;
        }
        if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
        if (!s_parked) s_state = AIRPLAY_STATE_PAUSED;
        if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
    }
    ap_send_response(&s_clients[cidx], head, 200, "Session: 1\r\n",
                     NULL, NULL, 0U);
}

static void ap_handle_teardown(ap_client_t *c, int cidx, const char *head)
{
    (void)c;
    ap_send_response(&s_clients[cidx], head, 200, "Session: 1\r\n",
                     NULL, NULL, 0U);
    ap_log("AIRPLAY: TEARDOWN");
    ap_client_drop(&s_clients[cidx]);
}

static void ap_handle_request(ap_client_t *c, int cidx, const char *head,
                              const char *body, size_t body_len)
{
    char method[16];
    char path[128];
    if (sscanf(head, "%15s %127s", method, path) != 2) {
        ap_send_response(c, head, 400, NULL, NULL, NULL, 0U);
        return;
    }
    if (strcmp(method, "OPTIONS") == 0) {
        ap_send_response(c, head, 200, kAirplayPublic, NULL, NULL, 0U);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/info") == 0) {
        const int n = ap_info_plist(s_plist, sizeof(s_plist));
        if (n > 0) {
            ap_send_response(c, head, 200, NULL, "application/x-apple-plist",
                             s_plist, (size_t)n);
        } else {
            ap_send_response(c, head, 500, NULL, NULL, NULL, 0U);
        }
    } else if (strcmp(method, "POST") == 0) {
        /* Only real AirPlay 2/HomeKit pairing endpoints are reported as an
         * unsupported sender. Optional AirPlay 1 helpers such as /feedback
         * or /auth-setup are simply declined without latching an error. */
        const bool pairing = strncmp(path, "/pair-", 6U) == 0 ||
                             strcmp(path, "/fp-setup") == 0;
        if (pairing) {
            ap_report_error_once("unsupported_pairing",
                                 "AirPlay 2/HomeKit pairing is not supported; use the AirPlay (RAOP) speaker");
        }
        ap_send_response(c, head, 501, NULL, NULL, NULL, 0U);
    } else if (strcmp(method, "ANNOUNCE") == 0) {
        ap_handle_announce(c, cidx, head, body, body_len);
    } else if (strcmp(method, "SETUP") == 0) {
        ap_handle_setup(c, cidx, head);
    } else if (strcmp(method, "RECORD") == 0) {
        ap_handle_record(c, cidx, head, body, body_len);
    } else if (strcmp(method, "SET_PARAMETER") == 0) {
        ap_handle_set_parameter(c, cidx, head, body, body_len);
    } else if (strcmp(method, "GET_PARAMETER") == 0) {
        ap_handle_get_parameter(c, cidx, head);
    } else if (strcmp(method, "FLUSH") == 0) {
        ap_handle_flush(c, cidx, head);
    } else if (strcmp(method, "PAUSE") == 0) {
        ap_handle_pause(c, cidx, head);
    } else if (strcmp(method, "TEARDOWN") == 0) {
        ap_handle_teardown(c, cidx, head);
    } else {
        ap_send_response(c, head, 501, NULL, NULL, NULL, 0U);
    }
}

static void ap_client_read(ap_client_t *c, int cidx)
{
    char *chunk = s_rx_chunk;
    for (;;) {
        const int got = recv(c->fd, chunk, sizeof(s_rx_chunk), 0);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (got <= 0) {
            ap_client_drop(c);
            return;
        }
        if (c->rx_len + (size_t)got >= sizeof(c->rx)) {
            ap_send_response(c, "", 413, NULL, NULL, NULL, 0U);
            ap_client_drop(c);
            return;
        }
        memcpy(c->rx + c->rx_len, chunk, (size_t)got);
        c->rx_len += (size_t)got;
    }
    for (;;) {
        if (!c->used) return;
        char *end = NULL;
        for (size_t i = 0U; i + 3U < c->rx_len; ++i) {
            if (c->rx[i] == '\r' && c->rx[i + 1U] == '\n' &&
                c->rx[i + 2U] == '\r' && c->rx[i + 3U] == '\n') {
                end = c->rx + i;
                break;
            }
        }
        if (end == NULL) break;
        const size_t header_len = (size_t)(end - c->rx) + 4U;
        if (header_len >= AP_HEAD_CAPACITY) {
            c->rx[0] = '\0';
            ap_send_response(c, "", 400, NULL, NULL, NULL, 0U);
            ap_client_drop(c);
            return;
        }
        char *head = s_req_head;
        memcpy(head, c->rx, header_len);
        head[header_len] = '\0';
        size_t clen = 0U;
        size_t clen_len = 0U;
        const char *cl = airplay_header_get(head, "Content-Length", &clen_len);
        if (cl != NULL && clen_len > 0U && clen_len < 16U) {
            char num[16];
            memcpy(num, cl, clen_len);
            num[clen_len] = '\0';
            const long v = strtol(num, NULL, 10);
            if (v < 0) {
                ap_send_response(c, head, 400, NULL, NULL, NULL, 0U);
                ap_client_drop(c);
                return;
            }
            clen = (size_t)v;
        }
        if (clen > AP_BODY_CAPACITY) {
            ap_send_response(c, head, 413, NULL, NULL, NULL, 0U);
            ap_client_drop(c);
            return;
        }
        if (c->rx_len < header_len + clen) break;
        char *body = s_req_body;
        if (clen > 0U) memcpy(body, c->rx + header_len, clen);
        body[clen] = '\0';
        ap_handle_request(c, cidx, head, body, clen);
        if (!c->used) return;
        const size_t total = header_len + clen;
        memmove(c->rx, c->rx + total, c->rx_len - total);
        c->rx_len -= total;
    }
}

static void ap_task(void *argument)
{
    (void)argument;
    for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
        s_clients[i].fd = -1;
        s_clients[i].used = false;
    }
    s_listen_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_listen_fd >= 0) {
        int one = 1;
        (void)setsockopt(s_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(AP_RTSP_PORT);
        if (bind(s_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 &&
            listen(s_listen_fd, 2) == 0) {
            const int flags = fcntl(s_listen_fd, F_GETFL, 0);
            if (flags >= 0) (void)fcntl(s_listen_fd, F_SETFL, flags | O_NONBLOCK);
            s_tcp_ready = true;
            ap_log("AIRPLAY: RTSP listening port=%d device_id=%s name=%s",
                   AP_RTSP_PORT, s_device_id, s_device_name);
        } else {
            ap_set_error("listener", "RTSP port 5000 bind/listen failed");
            close(s_listen_fd);
            s_listen_fd = -1;
        }
    } else {
        ap_set_error("listener", "RTSP socket creation failed");
    }

    while (s_running) {
        ap_handle_pending();
        /* Idle listener stays at the original low priority; only an active
         * AirPlay session promotes it above the network/TTS tasks. */
        const UBaseType_t want_prio = !s_session_active
            ? (UBaseType_t)AP_RTSP_TASK_IDLE_PRIO
            : (s_parked ? (UBaseType_t)AP_RTSP_TASK_PARKED_PRIO
                        : (UBaseType_t)AP_RTSP_TASK_PRIO);
        if (uxTaskPriorityGet(NULL) != want_prio) {
            vTaskPrioritySet(NULL, want_prio);
        }
        fd_set rfds;
        FD_ZERO(&rfds);
        int max_fd = -1;
        if (s_listen_fd >= 0) { FD_SET(s_listen_fd, &rfds); max_fd = s_listen_fd; }
        for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
            if (s_clients[i].used && s_clients[i].fd >= 0) {
                FD_SET(s_clients[i].fd, &rfds);
                if (s_clients[i].fd > max_fd) max_fd = s_clients[i].fd;
            }
        }
        if (s_audio_fd >= 0) { FD_SET(s_audio_fd, &rfds); if (s_audio_fd > max_fd) max_fd = s_audio_fd; }
        if (s_control_fd >= 0) { FD_SET(s_control_fd, &rfds); if (s_control_fd > max_fd) max_fd = s_control_fd; }
        if (s_timing_fd >= 0) { FD_SET(s_timing_fd, &rfds); if (s_timing_fd > max_fd) max_fd = s_timing_fd; }
        struct timeval tv;
        tv.tv_sec = 0;
        /* Wake 100 times/s only while an AirPlay session needs the reorder
         * timer; idle the task sleeps 10x/s so it does not preempt the
         * core-1 AFE/TTS work during normal voice operation. */
        tv.tv_usec = (s_session_active && !s_parked ? AP_SELECT_TIMEOUT_MS : 100) * 1000;
        const int64_t sel_start = esp_timer_get_time();
        const int ready = select(max_fd + 1, &rfds, NULL, NULL, &tv);
        const int64_t sel_done = esp_timer_get_time();
        if (sel_done - sel_start > s_sel_max_us) s_sel_max_us = (uint32_t)(sel_done - sel_start);
        if (ready < 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            ap_reorder_tick();
            continue;
        }
        if (ready == 0) {
            ap_reorder_tick();
            continue;
        }

        if (s_listen_fd >= 0 && FD_ISSET(s_listen_fd, &rfds)) {
            struct sockaddr_in peer;
            socklen_t peer_len = sizeof(peer);
            const int fd = accept(s_listen_fd, (struct sockaddr *)&peer, &peer_len);
            if (fd >= 0) {
                int slot = -1;
                for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
                    if (!s_clients[i].used) { slot = i; break; }
                }
                if (slot < 0) {
                    close(fd);
                } else {
                    ap_client_t *c = &s_clients[slot];
                    memset(c, 0, sizeof(*c));
                    c->used = true;
                    c->fd = fd;
                    c->peer = peer;
                    const int flags = fcntl(fd, F_GETFL, 0);
                    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
                    struct sockaddr_in local;
                    socklen_t local_len = sizeof(local);
                    memset(&local, 0, sizeof(local));
                    if (getsockname(fd, (struct sockaddr *)&local, &local_len) == 0 &&
                        local.sin_family == AF_INET) {
                        memcpy(c->local_ip, &local.sin_addr.s_addr, 4U);
                    } else {
                        memcpy(c->local_ip, &peer.sin_addr.s_addr, 4U);
                    }
                    s_connections += 1U;
                    ap_log("AIRPLAY: RTSP connection accepted");
                }
            }
        }
        for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
            if (s_clients[i].used && s_clients[i].fd >= 0 &&
                FD_ISSET(s_clients[i].fd, &rfds)) {
                ap_client_read(&s_clients[i], i);
            }
        }
        if (s_audio_fd >= 0 && FD_ISSET(s_audio_fd, &rfds)) ap_read_audio_udp();
        if (s_control_fd >= 0 && FD_ISSET(s_control_fd, &rfds)) ap_read_control_udp();
        if (s_timing_fd >= 0 && FD_ISSET(s_timing_fd, &rfds)) ap_read_timing_udp();
        ap_reorder_tick();
        if (s_audio_failed) ap_handle_pending();
    }

    for (int i = 0; i < AP_MAX_CLIENTS; ++i) {
        if (s_clients[i].used) ap_client_drop(&s_clients[i]);
    }
    ap_session_stop(true);
    if (s_listen_fd >= 0) { close(s_listen_fd); s_listen_fd = -1; }
    s_tcp_ready = false;
    s_running = false;
    s_task = NULL;
    ap_log("AIRPLAY: listener stopped");
    vTaskDelete(NULL);
}

/* ---- public API -------------------------------------------------------- */
void airplay_set_callbacks(const airplay_callbacks_t *callbacks, void *ctx)
{
    s_callbacks = callbacks != NULL ? *callbacks : (airplay_callbacks_t){0};
    s_cb_ctx = ctx;
}

void airplay_set_device_name(const char *name)
{
    if (name == NULL || name[0] == '\0') return;
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    (void)snprintf(s_device_name, sizeof(s_device_name), "%.32s", name);
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
}

const char *airplay_device_name(void)
{
    return s_device_name;
}

const char *airplay_device_id(void)
{
    return s_device_id;
}

void airplay_start(void)
{
    if (s_running) return;
    if (s_lock == NULL) s_lock = xSemaphoreCreateMutex();
    if (s_mac[0] == 0U && s_mac[1] == 0U && s_mac[2] == 0U) {
        if (esp_read_mac(s_mac, ESP_MAC_WIFI_STA) != ESP_OK) {
            memset(s_mac, 0, sizeof(s_mac));
        }
        airplay_format_device_id(s_mac, s_device_id, sizeof(s_device_id));
    }
    s_end_session_requested = false;
    s_park_requested = false;
    s_resume_requested = false;
    s_parked_resume_pending = false;
    s_running = true;
    if (s_ring_lock == NULL) s_ring_lock = xSemaphoreCreateMutex();
    /* Keep the RTSP/RTP task stack in PSRAM: the internal-RAM budget must
     * stay available for Wi-Fi/lwIP and the wake/AFE model allocation. */
    if (xTaskCreatePinnedToCoreWithCaps(ap_task, "airplay", AP_RTSP_TASK_STACK,
                                        NULL, AP_RTSP_TASK_PRIO, &s_task,
                                        AP_RTSP_TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_task = NULL;
        s_running = false;
        ap_set_error("task", "AirPlay task creation failed");
    }
}

void airplay_stop(void)
{
    if (!s_running && s_task == NULL) return;
    s_running = false;
    const int64_t start = esp_timer_get_time();
    while (s_task != NULL && (esp_timer_get_time() - start) < 3000000) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void airplay_shutdown(void)
{
    airplay_stop();
}

void airplay_park(void)
{
    if (!s_running) return;
    if (s_parked) return;
    s_park_requested = true;
    const int64_t start = esp_timer_get_time();
    while (!s_parked && (esp_timer_get_time() - start) < 2500000) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void airplay_resume(void)
{
    if (!s_running) return;
    if (!s_parked) return;
    s_parked_resume_pending = true;
    s_resume_requested = true;
    const int64_t start = esp_timer_get_time();
    while (s_parked && (esp_timer_get_time() - start) < 2500000) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void airplay_request_stop(void)
{
    if (!s_running) return;
    s_end_session_requested = true;
    const int64_t start = esp_timer_get_time();
    while (s_session_active && (esp_timer_get_time() - start) < 2500000) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

bool airplay_media_is_active(void)
{
    return (s_session_active && !s_parked) || s_parked;
}

bool airplay_media_is_playing(void)
{
    return s_session_active && s_audio_started && !s_parked &&
           s_state == AIRPLAY_STATE_PLAYING;
}

bool airplay_media_is_parked(void)
{
    return s_parked;
}

airplay_state_t airplay_media_state(void)
{
    return s_state;
}

const char *airplay_media_state_name(void)
{
    switch (s_state) {
    case AIRPLAY_STATE_CONNECTING: return "CONNECTING";
    case AIRPLAY_STATE_PLAYING: return "PLAYING";
    case AIRPLAY_STATE_PAUSED: return "PAUSED";
    case AIRPLAY_STATE_ERROR: return "ERROR";
    case AIRPLAY_STATE_IDLE:
    default: return "IDLE";
    }
}

void airplay_mark_busy_preemption(const char *reason)
{
    ap_log("AIRPLAY: busy preemption %s", reason != NULL ? reason : "");
}

void airplay_report_error(const char *code, const char *detail)
{
    ap_set_error(code, detail);
}

void airplay_status(airplay_status_t *status)
{
    if (status == NULL) return;
    memset(status, 0, sizeof(*status));
    if (s_lock != NULL) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    status->state = s_state;
    (void)snprintf(status->error_code, sizeof(status->error_code), "%s",
                   s_error_code);
    (void)snprintf(status->error_detail, sizeof(status->error_detail), "%s",
                   s_error_detail);
    (void)snprintf(status->device_name, sizeof(status->device_name), "%s",
                   s_device_name);
    (void)snprintf(status->device_id, sizeof(status->device_id), "%s",
                   s_device_id);
    status->tcp_ready = s_tcp_ready;
    status->active = (s_session_active && s_audio_started && !s_parked) ||
                     (s_session_active && s_state == AIRPLAY_STATE_CONNECTING);
    status->parked = s_parked;
    status->encrypted = s_encrypted;
    status->connections = s_connections;
    status->sample_rate = s_sample_rate;
    status->channels = s_channels;
    status->packets_received = s_packets_received;
    if (s_lock != NULL) (void)xSemaphoreGive(s_lock);
}

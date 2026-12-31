#ifndef YANKIVO_AIRPLAY_H
#define YANKIVO_AIRPLAY_H

/* LAN AirPlay (RAOP, AirPlay 1) audio receiver for the Voice HAT.
 *
 * Senders: iOS / macOS Control Center, Apple Music, iTunes, pyatv and other
 * RAOP clients. Transport: RTSP over TCP 5000, RTP audio over UDP, NTP-style
 * timing exchange, AES-128-CBC encrypted ALAC or L16 PCM. An AirPlay 2-only
 * sender that requires HomeKit pairing is rejected with an explicit error. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    AIRPLAY_STATE_IDLE = 0,
    AIRPLAY_STATE_CONNECTING,
    AIRPLAY_STATE_PLAYING,
    AIRPLAY_STATE_PAUSED,
    AIRPLAY_STATE_ERROR,
} airplay_state_t;

typedef struct {
    airplay_state_t state;
    char error_code[24];
    char error_detail[128];
    char device_name[33];
    char device_id[13];
    bool tcp_ready;
    bool active;
    bool parked;
    bool encrypted;
    unsigned connections;
    unsigned sample_rate;
    unsigned channels;
    uint32_t packets_received;
} airplay_status_t;

/* Starts the RTSP listener and worker task. Idempotent. */
void airplay_start(void);
void airplay_stop(void);

/* Wake-word park/resume: park frees the speaker session while keeping the
 * sender connection and playback state; resume continues from the same
 * stream position. */
void airplay_park(void);
void airplay_resume(void);
/* Ends the current sender session (used after a wake-word command). */
void airplay_request_stop(void);

/* Full-duplex audio session hooks used by the playback/wake paths.
 * airplay_media_is_active() is true for any owned sender session (including
 * CONNECTING and a sender-paused stream) so the normal wake listener and
 * configuration writes stay off; airplay_media_is_playing() is true only
 * while the AirPlay player actually holds the speaker session. */
bool airplay_media_is_active(void);
bool airplay_media_is_playing(void);
bool airplay_media_is_parked(void);
airplay_state_t airplay_media_state(void);
const char *airplay_media_state_name(void);
void airplay_mark_busy_preemption(const char *reason);

/* Wake-word / portal preemption: the RTSP task calls this before taking the
 * audio session for a new stream so an active voice turn is cancelled. */
typedef struct {
    void (*prepare)(void *ctx);
} airplay_callbacks_t;

void airplay_set_callbacks(const airplay_callbacks_t *callbacks, void *ctx);
void airplay_report_error(const char *code, const char *detail);
void airplay_status(airplay_status_t *status);
void airplay_set_device_name(const char *name);
const char *airplay_device_id(void);
const char *airplay_device_name(void);
void airplay_shutdown(void);

#endif

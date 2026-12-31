#ifndef YANKIVO_TURN_H
#define YANKIVO_TURN_H

#include <stdbool.h>
#include <stdint.h>
#include "app_config.h"
#include "esp_err.h"

typedef enum {
    TURN_IDLE = 0,
    TURN_LISTEN_WAKE,
    TURN_CAPTURE,
    TURN_STT,
    TURN_LLM,
    TURN_TTS,
    TURN_PLAY,
    TURN_ERROR,
    TURN_RECONFIG,
} turn_state_t;

typedef void (*turn_status_fn)(turn_state_t state, esp_err_t error);
esp_err_t turn_init(const ykv_app_config_t *config);
bool turn_request(void); /* Can be called from the HTTP worker or wake task. */
bool turn_in_progress(void);
/* Atomically exclude new turns, then wait for wake audio ownership release.
 * A failed config save must call turn_cancel_reconfigure(). A preparation that
 * was claimed by turn_exclusive_acquire() is consumed without a second claim. */
bool turn_prepare_reconfigure(void);
void turn_cancel_reconfigure(void);
/* Portal-owned exclusive turn exclusion for backup/restore or manual audio
 * playback. Returns false while a turn or pending turn exists. Pair with
 * turn_exclusive_release(), except that a successful configuration save made
 * through publish_config() consumes the claim and the deferred restart takes
 * over. */
bool turn_exclusive_acquire(void);
void turn_exclusive_release(void);
void turn_poll(void);
void turn_set_status(turn_status_fn callback);
bool turn_is_busy(void);
/* Cooperatively interrupt an in-flight turn (capture stop or between STT/LLM/
 * TTS stages) when an AirPlay ANNOUNCE preempts the speaker. The worker returns
 * to IDLE without latching a red error for the cancellation. */
void turn_cancel_active(void);
const char *turn_last_error(void);

#endif

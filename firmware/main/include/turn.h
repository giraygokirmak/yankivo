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
 * A failed config save must call turn_cancel_reconfigure(). */
bool turn_prepare_reconfigure(void);
void turn_cancel_reconfigure(void);
void turn_poll(void);
void turn_set_status(turn_status_fn callback);
bool turn_is_busy(void);
const char *turn_last_error(void);

#endif

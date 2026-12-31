#ifndef YANKIVO_WAKE_H
#define YANKIVO_WAKE_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t wake_init(void);

/* Disable and wait until wake capture has released the shared audio arena. */
void wake_set_enabled(bool enabled);
void wake_notify_capture_complete(void);
/* Consume a latched wake-word detection from the main loop (internal stack). */
bool wake_take_detected(void);

/* AirPlay-time wake capture: runs AFE (AEC reference from the AirPlay
 * playback signal) + NSNet2 + WakeNet10 against the full-duplex AirPlay
 * session. */
bool wake_airplay_start(void);
void wake_airplay_stop(void);
bool wake_airplay_take_detected(void);

#endif

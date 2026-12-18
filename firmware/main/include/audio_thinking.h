#ifndef YANKIVO_AUDIO_THINKING_H
#define YANKIVO_AUDIO_THINKING_H

#include <stdbool.h>
#include "esp_err.h"

/* Starts the "thinking" prompt on the Voice HAT speaker as a heartbeat: the
 * whole prompt with a 20 ms taper on both edges, then a 0.60 s silent gap,
 * repeated until stopped, with a fade-in from silence at the start and a
 * fade-out when ykv_thinking_stop() is called. The PCM stays in flash; only
 * the task stack and the 32 level peaks are held in RAM. Returns
 * ESP_ERR_INVALID_STATE when audio is not ready or a prompt is already
 * running. Never blocks. */
esp_err_t ykv_thinking_start(void);

/* Stops the prompt with a short fade-out and releases the audiosession. Safe
 * to call at any time, including when the prompt is not running. Must not be
 * called from the prompt's own task. Bounded by the fade length. */
void ykv_thinking_stop(void);

bool ykv_thinking_active(void);

/* Current segment level 0..100 for the status indicator (0 when inactive). */
unsigned ykv_thinking_level(void);

#endif

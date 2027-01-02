#ifndef YANKIVO_STATUS_LED_H
#define YANKIVO_STATUS_LED_H

#include <stdbool.h>
#include "esp_err.h"

/* Onboard ESP32-S3-DevKitC-1 addressable RGB status LED (WS2812-compatible
 * single pixel on GPIO38, v1.1 board). All calls are safe before/without a
 * successfully initialised LED. */
esp_err_t status_led_init(void);

/* User speech is being captured for STT (wake/initial capture or the
 * post-playback follow-up listening window): solid green while listening.
 * Idle has no LED indication; Wi-Fi readiness is not shown. */
void status_led_set_listening(bool listening);

/* An accepted turn is being processed (STT/LLM/thinking/TTS playback):
 * rainbow pulse that continues through playback end until the turn closes
 * or a follow-up listening window starts. */
void status_led_set_processing(bool processing);

/* Wi-Fi association got an IP: show solid green for 1 s once, then return to
 * the normal state (off when idle). */
void status_led_notify_wifi_connected(void);

/* Runtime error: latched solid red until the next successful completion or
 * accepted wake clears it. */
void status_led_report_error(void);

/* Fatal startup error: solid red until restart. */
void status_led_set_fatal_error(bool active);

/* Clear transient error events after a successful turn/completion. Fatal
 * startup errors remain latched until restart. */
void status_led_clear_error_events(void);

#endif

#ifndef YANKIVO_STATUS_LED_H
#define YANKIVO_STATUS_LED_H

#include <stdbool.h>
#include "esp_err.h"

/* Onboard ESP32-S3-DevKitC-1 addressable RGB status LED (WS2812-compatible
 * single pixel on GPIO38, v1.1 board). All calls are safe before/without a
 * successfully initialised LED. */
esp_err_t status_led_init(void);

/* Main marks the product runtime ready after portal/audio/wake startup. The
 * ready blue state additionally requires a connected STA. */
void status_led_set_ready(bool ready);

/* WakeNet (or an equivalent accepted wake) detected: solid green for a short
 * hold window, unless an error has higher priority. */
void status_led_notify_wake_detected(void);

/* Runtime error: latched solid red until the next successful completion or
 * accepted wake clears it. */
void status_led_report_error(void);

/* Fatal startup error: solid red until restart. */
void status_led_set_fatal_error(bool active);

/* Clear transient error events after a successful turn/completion. Fatal
 * startup errors remain latched until restart. */
void status_led_clear_error_events(void);

#endif

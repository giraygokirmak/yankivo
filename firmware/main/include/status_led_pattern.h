#ifndef YANKIVO_STATUS_LED_PATTERN_H
#define YANKIVO_STATUS_LED_PATTERN_H

#include <stdbool.h>
#include <stdint.h>

/* Pure status-LED state/colour selection, kept free of ESP-IDF dependencies
 * so the priority rules and animation are host-testable. */
typedef struct {
    bool fatal_error;        /* fatal startup error: solid red until restart */
    bool error;              /* transient error indication: solid red */
    bool processing;         /* active turn STT/LLM/TTS/playback: rainbow pulse */
    bool listening;          /* capturing user speech for STT: solid green */
    bool setup_ap;           /* yankivo-setup AP broadcast: orange blink, highest priority */
    bool wifi_connecting;    /* saved Wi-Fi target, not connected yet: blue blink */
    bool wifi_connected_ack; /* one-shot 1 s green acknowledgement after connection */
} status_led_inputs_t;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} status_led_rgb_t;

typedef enum {
    STATUS_LED_MODE_OFF = 0,
    STATUS_LED_MODE_GREEN,
    STATUS_LED_MODE_RED,
    STATUS_LED_MODE_RAINBOW,
    STATUS_LED_MODE_SETUP_AP_BLINK,
    STATUS_LED_MODE_WIFI_CONNECTING_BLINK,
    STATUS_LED_MODE_WIFI_CONNECTED_GREEN,
} status_led_mode_t;

status_led_mode_t status_led_select(const status_led_inputs_t *inputs);
status_led_rgb_t status_led_render(const status_led_inputs_t *inputs,
                                   uint32_t now_ms);
const char *status_led_mode_name(status_led_mode_t mode);

#endif

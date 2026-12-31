#ifndef YANKIVO_STATUS_LED_PATTERN_H
#define YANKIVO_STATUS_LED_PATTERN_H

#include <stdbool.h>
#include <stdint.h>

/* Pure status-LED state/colour selection, kept free of ESP-IDF dependencies
 * so the priority rules and animation are host-testable. */
typedef struct {
    bool error;      /* any error indication: solid red, highest priority */
    bool wake;       /* wake word recently detected: solid green */
    bool heartbeat;  /* thinking/heartbeat prompt is playing: rainbow pulse */
    bool wifi_ready; /* STA connected and time-synchronised: solid blue */
} status_led_inputs_t;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} status_led_rgb_t;

typedef enum {
    STATUS_LED_MODE_OFF = 0,
    STATUS_LED_MODE_BLUE,
    STATUS_LED_MODE_GREEN,
    STATUS_LED_MODE_RED,
    STATUS_LED_MODE_RAINBOW,
} status_led_mode_t;

status_led_mode_t status_led_select(const status_led_inputs_t *inputs);
status_led_rgb_t status_led_render(const status_led_inputs_t *inputs,
                                   uint32_t now_ms);
const char *status_led_mode_name(status_led_mode_t mode);

#endif

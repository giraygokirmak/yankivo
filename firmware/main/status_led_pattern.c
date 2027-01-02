#include "status_led_pattern.h"

#include <stddef.h>

#define STATUS_LED_HUE_PERIOD_MS 2400U
#define STATUS_LED_PULSE_PERIOD_MS 800U
/* On/off blinks for Wi-Fi and setup-AP indication: 500 ms on, 500 ms off. */
#define STATUS_LED_BLINK_PERIOD_MS 1000U
#define STATUS_LED_BLINK_ON_MS 500U

status_led_mode_t status_led_select(const status_led_inputs_t *inputs)
{
    if (inputs == NULL) return STATUS_LED_MODE_OFF;
    /* The open yankivo-setup AP is indicated in every condition. */
    if (inputs->setup_ap) return STATUS_LED_MODE_SETUP_AP_BLINK;
    if (inputs->fatal_error) return STATUS_LED_MODE_RED;
    /* A saved Wi-Fi target not yet connected blinks blue until it obtains an
     * IP; transient join errors do not replace this startup/reconnect
     * indication. Fatal startup errors stay red. The one-shot green ack wins
     * over a coincident connecting flag. */
    if (inputs->wifi_connected_ack) return STATUS_LED_MODE_WIFI_CONNECTED_GREEN;
    if (inputs->wifi_connecting) return STATUS_LED_MODE_WIFI_CONNECTING_BLINK;
    if (inputs->error) return STATUS_LED_MODE_RED;
    if (inputs->processing) return STATUS_LED_MODE_RAINBOW;
    if (inputs->listening) return STATUS_LED_MODE_GREEN;
    return STATUS_LED_MODE_OFF;
}

static status_led_rgb_t blink(status_led_rgb_t rgb, uint32_t now_ms)
{
    const status_led_rgb_t off = {0U, 0U, 0U};
    if ((now_ms % STATUS_LED_BLINK_PERIOD_MS) < STATUS_LED_BLINK_ON_MS) {
        return rgb;
    }
    return off;
}

static status_led_rgb_t scale_rgb(status_led_rgb_t rgb, uint32_t brightness)
{
    status_led_rgb_t out;
    if (brightness > 255U) brightness = 255U;
    out.r = (uint8_t)(((uint32_t)rgb.r * brightness) / 255U);
    out.g = (uint8_t)(((uint32_t)rgb.g * brightness) / 255U);
    out.b = (uint8_t)(((uint32_t)rgb.b * brightness) / 255U);
    return out;
}

static status_led_rgb_t rainbow(uint32_t now_ms)
{
    const uint32_t hue = (now_ms % STATUS_LED_HUE_PERIOD_MS) * 360U /
                         STATUS_LED_HUE_PERIOD_MS;
    const uint32_t sector = hue / 60U;
    const uint32_t fraction = hue % 60U;
    const uint32_t rise = (255U * fraction) / 60U;
    const uint32_t fall = 255U - rise;
    status_led_rgb_t rgb;
    switch (sector) {
    case 0U: rgb.r = 255U; rgb.g = (uint8_t)rise; rgb.b = 0U; break;
    case 1U: rgb.r = (uint8_t)fall; rgb.g = 255U; rgb.b = 0U; break;
    case 2U: rgb.r = 0U; rgb.g = 255U; rgb.b = (uint8_t)rise; break;
    case 3U: rgb.r = 0U; rgb.g = (uint8_t)fall; rgb.b = 255U; break;
    case 4U: rgb.r = (uint8_t)rise; rgb.g = 0U; rgb.b = 255U; break;
    default: rgb.r = 255U; rgb.g = 0U; rgb.b = (uint8_t)fall; break;
    }
    const uint32_t phase = now_ms % STATUS_LED_PULSE_PERIOD_MS;
    const uint32_t half = STATUS_LED_PULSE_PERIOD_MS / 2U;
    const uint32_t brightness = phase < half
        ? (phase * 255U) / half
        : ((STATUS_LED_PULSE_PERIOD_MS - phase) * 255U) / half;
    return scale_rgb(rgb, brightness);
}

status_led_rgb_t status_led_render(const status_led_inputs_t *inputs,
                                   uint32_t now_ms)
{
    const status_led_rgb_t off = {0U, 0U, 0U};
    switch (status_led_select(inputs)) {
    case STATUS_LED_MODE_RED: {
        const status_led_rgb_t rgb = {255U, 0U, 0U};
        return rgb;
    }
    case STATUS_LED_MODE_GREEN: {
        const status_led_rgb_t rgb = {0U, 255U, 0U};
        return rgb;
    }
    case STATUS_LED_MODE_WIFI_CONNECTED_GREEN: {
        const status_led_rgb_t rgb = {0U, 255U, 0U};
        return rgb;
    }
    case STATUS_LED_MODE_RAINBOW:
        return rainbow(now_ms);
    case STATUS_LED_MODE_SETUP_AP_BLINK: {
        const status_led_rgb_t orange = {255U, 128U, 0U};
        return blink(orange, now_ms);
    }
    case STATUS_LED_MODE_WIFI_CONNECTING_BLINK: {
        const status_led_rgb_t blue = {0U, 0U, 255U};
        return blink(blue, now_ms);
    }
    case STATUS_LED_MODE_OFF:
    default:
        return off;
    }
}

const char *status_led_mode_name(status_led_mode_t mode)
{
    switch (mode) {
    case STATUS_LED_MODE_RED: return "error/red";
    case STATUS_LED_MODE_GREEN: return "listening/green";
    case STATUS_LED_MODE_RAINBOW: return "processing/rainbow";
    case STATUS_LED_MODE_SETUP_AP_BLINK: return "setup-ap/orange-blink";
    case STATUS_LED_MODE_WIFI_CONNECTING_BLINK:
        return "wifi-connecting/blue-blink";
    case STATUS_LED_MODE_WIFI_CONNECTED_GREEN:
        return "wifi-connected/green";
    case STATUS_LED_MODE_OFF:
    default: return "off";
    }
}

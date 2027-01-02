#include "unity.h"
#include "status_led_pattern.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static status_led_inputs_t inputs(bool error, bool processing, bool listening)
{
    status_led_inputs_t value;
    memset(&value, 0, sizeof(value));
    value.error = error;
    value.processing = processing;
    value.listening = listening;
    return value;
}

static status_led_inputs_t wifi_inputs(bool setup_ap, bool connecting, bool ack)
{
    status_led_inputs_t value;
    memset(&value, 0, sizeof(value));
    value.setup_ap = setup_ap;
    value.wifi_connecting = connecting;
    value.wifi_connected_ack = ack;
    return value;
}

static void test_mode_selection(void)
{
    const status_led_inputs_t none = inputs(false, false, false);
    const status_led_inputs_t listening = inputs(false, false, true);
    const status_led_inputs_t processing = inputs(false, true, false);
    const status_led_inputs_t both = inputs(false, true, true);
    const status_led_inputs_t err = inputs(true, true, true);
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_OFF, status_led_select(&none));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_GREEN, status_led_select(&listening));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RAINBOW, status_led_select(&processing));
    /* An active processing turn wins over a coincident listening flag. */
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RAINBOW, status_led_select(&both));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RED, status_led_select(&err));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_OFF, status_led_select(NULL));
}

static void test_solid_colours(void)
{
    const status_led_inputs_t off = inputs(false, false, false);
    const status_led_inputs_t green = inputs(false, false, true);
    const status_led_inputs_t red = inputs(true, false, false);
    const status_led_rgb_t c_off = status_led_render(&off, 0U);
    const status_led_rgb_t c_green = status_led_render(&green, 1234U);
    const status_led_rgb_t c_red = status_led_render(&red, 1234U);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.r);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.b);
    TEST_ASSERT_EQUAL_UINT8(0U, c_green.r);
    TEST_ASSERT_EQUAL_UINT8(255U, c_green.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_green.b);
    TEST_ASSERT_EQUAL_UINT8(255U, c_red.r);
    TEST_ASSERT_EQUAL_UINT8(0U, c_red.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_red.b);
}

static void test_idle_has_no_blue_indication(void)
{
    /* Wi-Fi/idle is not an LED input at all: with no active turn the render
     * must be fully off at any time sample. */
    const status_led_inputs_t idle = inputs(false, false, false);
    for (uint32_t t = 0U; t < 2400U; t += 100U) {
        const status_led_rgb_t rgb = status_led_render(&idle, t);
        TEST_ASSERT_EQUAL_UINT8(0U, rgb.r);
        TEST_ASSERT_EQUAL_UINT8(0U, rgb.g);
        TEST_ASSERT_EQUAL_UINT8(0U, rgb.b);
    }
}

static void test_processing_rainbow_pulse(void)
{
    const status_led_inputs_t beat = inputs(false, true, false);
    const status_led_rgb_t black = status_led_render(&beat, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, black.r);
    TEST_ASSERT_EQUAL_UINT8(0U, black.g);
    TEST_ASSERT_EQUAL_UINT8(0U, black.b);
    /* 800 ms is another pulse trough (black); 400 ms is a pulse peak. */
    const status_led_rgb_t trough = status_led_render(&beat, 800U);
    TEST_ASSERT_EQUAL_UINT8(0U, trough.r);
    TEST_ASSERT_EQUAL_UINT8(0U, trough.g);
    TEST_ASSERT_EQUAL_UINT8(0U, trough.b);
    const status_led_rgb_t peak = status_led_render(&beat, 400U);
    TEST_ASSERT_TRUE(peak.r != 0U || peak.g != 0U || peak.b != 0U);

    /* Colours sweep through the full hue cycle, with at least two distinct
     * non-black pixels and every channel bounded to the 8-bit range. */
    status_led_rgb_t first_nonblack = {0U, 0U, 0U};
    bool distinct = false;
    for (uint32_t t = 0U; t < 2400U; t += 50U) {
        const status_led_rgb_t rgb = status_led_render(&beat, t);
        TEST_ASSERT_TRUE(rgb.r <= 255U && rgb.g <= 255U && rgb.b <= 255U);
        if (rgb.r != 0U || rgb.g != 0U || rgb.b != 0U) {
            if (first_nonblack.r == 0U && first_nonblack.g == 0U &&
                first_nonblack.b == 0U) {
                first_nonblack = rgb;
            } else if (rgb.r != first_nonblack.r || rgb.g != first_nonblack.g ||
                       rgb.b != first_nonblack.b) {
                distinct = true;
            }
        }
    }
    TEST_ASSERT_TRUE(distinct);
}

static void test_wifi_and_setup_ap_patterns(void)
{
    const status_led_inputs_t ap = wifi_inputs(true, true, false);
    const status_led_inputs_t conn = wifi_inputs(false, true, false);
    const status_led_inputs_t ack = wifi_inputs(false, false, true);
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_SETUP_AP_BLINK, status_led_select(&ap));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_WIFI_CONNECTING_BLINK,
                      status_led_select(&conn));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_WIFI_CONNECTED_GREEN,
                      status_led_select(&ack));

    /* setup-ap overrides error/processing/listening; blue connecting stays
     * below error so a failed join is still visible as red. */
    status_led_inputs_t ap_err = wifi_inputs(true, false, false);
    ap_err.error = true;
    ap_err.processing = true;
    ap_err.listening = true;
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_SETUP_AP_BLINK,
                      status_led_select(&ap_err));
    status_led_inputs_t conn_err = wifi_inputs(false, true, false);
    conn_err.error = true;
    /* Join-time transient errors do not hide the blue connecting blink. */
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_WIFI_CONNECTING_BLINK,
                      status_led_select(&conn_err));
    status_led_inputs_t conn_fatal = wifi_inputs(false, true, false);
    conn_fatal.fatal_error = true;
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RED, status_led_select(&conn_fatal));
    status_led_inputs_t conn_ack = wifi_inputs(false, true, true);
    /* Connects gets the green acknowledgement before the connecting blink. */
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_WIFI_CONNECTED_GREEN,
                      status_led_select(&conn_ack));

    /* Setup AP is orange blinking regardless of other inputs: 500 ms on/off. */
    const status_led_rgb_t ap_on = status_led_render(&ap, 100U);
    const status_led_rgb_t ap_off = status_led_render(&ap, 600U);
    TEST_ASSERT_EQUAL_UINT8(255U, ap_on.r);
    TEST_ASSERT_EQUAL_UINT8(128U, ap_on.g);
    TEST_ASSERT_EQUAL_UINT8(0U, ap_on.b);
    TEST_ASSERT_EQUAL_UINT8(0U, ap_off.r);
    TEST_ASSERT_EQUAL_UINT8(0U, ap_off.g);
    TEST_ASSERT_EQUAL_UINT8(0U, ap_off.b);

    /* Connecting blue blink and one-shot green ack. */
    const status_led_rgb_t conn_on = status_led_render(&conn, 100U);
    const status_led_rgb_t conn_off = status_led_render(&conn, 600U);
    TEST_ASSERT_EQUAL_UINT8(0U, conn_on.r);
    TEST_ASSERT_EQUAL_UINT8(0U, conn_on.g);
    TEST_ASSERT_EQUAL_UINT8(255U, conn_on.b);
    TEST_ASSERT_EQUAL_UINT8(0U, conn_off.b);
    const status_led_rgb_t ack_rgb = status_led_render(&ack, 100U);
    TEST_ASSERT_EQUAL_UINT8(0U, ack_rgb.r);
    TEST_ASSERT_EQUAL_UINT8(255U, ack_rgb.g);
    TEST_ASSERT_EQUAL_UINT8(0U, ack_rgb.b);
}

static void test_mode_names(void)
{
    TEST_ASSERT_EQUAL_STRING("off", status_led_mode_name(STATUS_LED_MODE_OFF));
    TEST_ASSERT_EQUAL_STRING("listening/green",
                             status_led_mode_name(STATUS_LED_MODE_GREEN));
    TEST_ASSERT_EQUAL_STRING("error/red", status_led_mode_name(STATUS_LED_MODE_RED));
    TEST_ASSERT_EQUAL_STRING("processing/rainbow",
                             status_led_mode_name(STATUS_LED_MODE_RAINBOW));
    TEST_ASSERT_EQUAL_STRING("setup-ap/orange-blink",
                             status_led_mode_name(STATUS_LED_MODE_SETUP_AP_BLINK));
    TEST_ASSERT_EQUAL_STRING("wifi-connecting/blue-blink",
                             status_led_mode_name(STATUS_LED_MODE_WIFI_CONNECTING_BLINK));
    TEST_ASSERT_EQUAL_STRING("wifi-connected/green",
                             status_led_mode_name(STATUS_LED_MODE_WIFI_CONNECTED_GREEN));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mode_selection);
    RUN_TEST(test_solid_colours);
    RUN_TEST(test_idle_has_no_blue_indication);
    RUN_TEST(test_processing_rainbow_pulse);
    RUN_TEST(test_wifi_and_setup_ap_patterns);
    RUN_TEST(test_mode_names);
    return UNITY_END();
}

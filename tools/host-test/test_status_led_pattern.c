#include "unity.h"
#include "status_led_pattern.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static status_led_inputs_t inputs(bool error, bool wake, bool heartbeat,
                                  bool wifi_ready)
{
    status_led_inputs_t value;
    memset(&value, 0, sizeof(value));
    value.error = error;
    value.wake = wake;
    value.heartbeat = heartbeat;
    value.wifi_ready = wifi_ready;
    return value;
}

static void test_mode_selection(void)
{
    const status_led_inputs_t none = inputs(false, false, false, false);
    const status_led_inputs_t wifi = inputs(false, false, false, true);
    const status_led_inputs_t wake = inputs(false, true, false, true);
    const status_led_inputs_t beat = inputs(false, false, true, true);
    const status_led_inputs_t err = inputs(true, true, true, true);
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_OFF, status_led_select(&none));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_BLUE, status_led_select(&wifi));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_GREEN, status_led_select(&wake));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RAINBOW, status_led_select(&beat));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_RED, status_led_select(&err));
    TEST_ASSERT_EQUAL(STATUS_LED_MODE_OFF, status_led_select(NULL));
}

static void test_solid_colours(void)
{
    const status_led_inputs_t off = inputs(false, false, false, false);
    const status_led_inputs_t blue = inputs(false, false, false, true);
    const status_led_inputs_t green = inputs(false, true, false, true);
    const status_led_inputs_t red = inputs(true, false, false, true);
    const status_led_rgb_t c_off = status_led_render(&off, 0U);
    const status_led_rgb_t c_blue = status_led_render(&blue, 1234U);
    const status_led_rgb_t c_green = status_led_render(&green, 1234U);
    const status_led_rgb_t c_red = status_led_render(&red, 1234U);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.r);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_off.b);
    TEST_ASSERT_EQUAL_UINT8(0U, c_blue.r);
    TEST_ASSERT_EQUAL_UINT8(0U, c_blue.g);
    TEST_ASSERT_EQUAL_UINT8(255U, c_blue.b);
    TEST_ASSERT_EQUAL_UINT8(0U, c_green.r);
    TEST_ASSERT_EQUAL_UINT8(255U, c_green.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_green.b);
    TEST_ASSERT_EQUAL_UINT8(255U, c_red.r);
    TEST_ASSERT_EQUAL_UINT8(0U, c_red.g);
    TEST_ASSERT_EQUAL_UINT8(0U, c_red.b);
}

static void test_heartbeat_rainbow_pulse(void)
{
    const status_led_inputs_t beat = inputs(false, false, true, false);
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

static void test_mode_names(void)
{
    TEST_ASSERT_EQUAL_STRING("off", status_led_mode_name(STATUS_LED_MODE_OFF));
    TEST_ASSERT_EQUAL_STRING("ready/blue", status_led_mode_name(STATUS_LED_MODE_BLUE));
    TEST_ASSERT_EQUAL_STRING("wake/green", status_led_mode_name(STATUS_LED_MODE_GREEN));
    TEST_ASSERT_EQUAL_STRING("error/red", status_led_mode_name(STATUS_LED_MODE_RED));
    TEST_ASSERT_EQUAL_STRING("heartbeat/rainbow",
                             status_led_mode_name(STATUS_LED_MODE_RAINBOW));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mode_selection);
    RUN_TEST(test_solid_colours);
    RUN_TEST(test_heartbeat_rainbow_pulse);
    RUN_TEST(test_mode_names);
    return UNITY_END();
}

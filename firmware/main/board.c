#include "board.h"

static bool s_amplifier_requested;
static esp_err_t s_amplifier_error;
static bool s_amplifier_output_ready;

esp_err_t board_set_amplifier(bool enabled)
{
    if (enabled && !s_amplifier_output_ready) {
        s_amplifier_requested = false;
        s_amplifier_error = ESP_ERR_INVALID_STATE;
        return s_amplifier_error;
    }
    const esp_err_t err = gpio_set_level(YANKIVO_GPIO_AMP_ENABLE, enabled ? 1 : 0);
    const bool observed = gpio_get_level(YANKIVO_GPIO_AMP_ENABLE) == (enabled ? 1 : 0);
    if (err == ESP_OK && observed) {
        s_amplifier_requested = enabled;
        s_amplifier_error = ESP_OK;
    } else {
        s_amplifier_error = err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
        // A failed low request cannot prove that the previous high state ended.
        // Keep the successful-enable latch set until a low readback succeeds.
        (void)gpio_set_level(YANKIVO_GPIO_AMP_ENABLE, 0);
    }
    // A GPIO readback is a software observation, not evidence of safe voltage
    // at the speaker or of an enabled MAX98357A output stage.
    return err == ESP_OK && observed ? ESP_OK : s_amplifier_error;
}

void board_init_safety(void)
{
    s_amplifier_requested = false;
    s_amplifier_output_ready = false;
    s_amplifier_error = ESP_OK;
    const esp_err_t latch_err = gpio_set_level(YANKIVO_GPIO_AMP_ENABLE, 0);
    const gpio_config_t safe_output = {
        .pin_bit_mask = 1ULL << YANKIVO_GPIO_AMP_ENABLE,
        /* gpio_hal_get_level() always returns zero for an output-only pad.
         * Keep digital input enabled so the software pad observation can see
         * its own driven level. This is not an external voltage measurement. */
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t config_err = gpio_config(&safe_output);
    const esp_err_t level_err = config_err == ESP_OK ? board_set_amplifier(false) : config_err;
    s_amplifier_error = latch_err != ESP_OK ? latch_err : level_err;
    s_amplifier_output_ready = s_amplifier_error == ESP_OK;

    const gpio_config_t inputs = {
        .pin_bit_mask = (1ULL << YANKIVO_GPIO_BOOT) |
                        (1ULL << YANKIVO_GPIO_DIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&inputs);

    // GPIO2 is a boot-strapping pin. Do not drive the candidate LED before
    // verifying its actual mapping and active level on this NodeMCU revision.
}

esp_err_t board_amplifier_error(void)
{
    return s_amplifier_error;
}

bool board_amplifier_requested(void)
{
    return s_amplifier_requested;
}

bool board_is_boot_pressed(void)
{
    // The active-low BOOT mapping must still be verified on the actual board.
    return gpio_get_level(YANKIVO_GPIO_BOOT) == 0;
}

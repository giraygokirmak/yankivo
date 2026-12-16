#ifndef YANKIVO_BOARD_H
#define YANKIVO_BOARD_H

#include <stdbool.h>
#include "driver/gpio.h"
#include "esp_err.h"

#define YANKIVO_GPIO_BCLK 26
#define YANKIVO_GPIO_LRCLK 25
#define YANKIVO_GPIO_DOUT 22
#define YANKIVO_GPIO_DIN 34
#define YANKIVO_GPIO_AMP_ENABLE 27
#define YANKIVO_GPIO_BOOT 0
// NODE MCU boards commonly expose an LED on GPIO2. Never drive it until verified.
#define YANKIVO_GPIO_LED_CANDIDATE 2

void board_init_safety(void);
esp_err_t board_set_amplifier(bool enabled);
esp_err_t board_amplifier_error(void);
bool board_amplifier_requested(void);
bool board_is_boot_pressed(void);

#endif

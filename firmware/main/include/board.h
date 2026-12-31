#ifndef YANKIVO_BOARD_H
#define YANKIVO_BOARD_H

#include <stdbool.h>
#include "driver/gpio.h"
#include "esp_err.h"

/* ESP32-S3-DevKitC-1 N16R8 target pin map (hardware/esp32-s3-devkitc-1-n16r8.md).
 * Bootloader flash/Octal-PSRAM pins GPIO26-37, strapping pins GPIO3/45/46 and
 * the USB pins GPIO19/20 are intentionally unused here. */
#define YANKIVO_GPIO_BCLK 15
#define YANKIVO_GPIO_LRCLK 16
#define YANKIVO_GPIO_DOUT 17
#define YANKIVO_GPIO_DIN 18
#define YANKIVO_GPIO_AMP_ENABLE 21
#define YANKIVO_GPIO_BOOT 0
/* DevKitC-1 revisions place the onboard addressable RGB LED on different
 * pins: v1.1 uses GPIO38, the first revision uses GPIO48. Both are driven
 * (the unused pin is a harmless free header pin on the other revision). */
#define YANKIVO_GPIO_LED_V11 38
#define YANKIVO_GPIO_LED_V10 48
#define YANKIVO_GPIO_LED_CANDIDATE YANKIVO_GPIO_LED_V11

void board_init_safety(void);
esp_err_t board_set_amplifier(bool enabled);
esp_err_t board_amplifier_error(void);
bool board_amplifier_requested(void);
bool board_is_boot_pressed(void);

#endif

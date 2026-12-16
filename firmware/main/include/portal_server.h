#ifndef YANKIVO_PORTAL_SERVER_H
#define YANKIVO_PORTAL_SERVER_H

#include "app_config.h"
#include "esp_err.h"
#include <stdbool.h>

typedef struct {
    /* Called only when a fully validated, complete config arrives.
     * The callback must persist and then trigger the reset/STA restart.
     * Return ESP_OK only after the store has accepted it; a failure leaves
     * the previous published config untouched. */
    esp_err_t (*publish)(const ykv_app_config_t *config, char *error_out,
                         size_t error_out_size, uint32_t *generation_out);
    /* "Run one turn now" button (test trigger before WakeNet is wired). */
    /* Return true only if accepted; HTTP provides the generic transport reply. */
    bool (*trigger_turn)(void);
} portal_callbacks_t;

esp_err_t portal_server_start(const ykv_app_config_t *initial,
                              const portal_callbacks_t *callbacks);

#endif

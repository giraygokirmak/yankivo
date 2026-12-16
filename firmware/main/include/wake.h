#ifndef YANKIVO_WAKE_H
#define YANKIVO_WAKE_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t wake_init(void);

/* Disable and wait until wake capture has released the shared audio arena. */
void wake_set_enabled(bool enabled);
void wake_notify_capture_complete(void);

#endif

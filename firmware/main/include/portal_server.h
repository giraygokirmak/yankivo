#ifndef YANKIVO_PORTAL_SERVER_H
#define YANKIVO_PORTAL_SERVER_H

#include "app_config.h"
#include "provisioning.h"
#include "esp_err.h"
#include <stdbool.h>

typedef struct {
    /* Called only for a validated Wi-Fi-stage or complete configuration.
     * The callback persists the candidate and marks its generation unverified,
     * then arms the deferred restart so boot-time APSTA validation runs.
     * Return ESP_OK only after the store has accepted it; a failure leaves
     * the previous published config untouched. */
    esp_err_t (*publish)(const ykv_app_config_t *config, char *error_out,
                         size_t error_out_size, uint32_t *generation_out);
    /* "Run one turn now" button (test trigger before WakeNet is wired). */
    /* Return true only if accepted; HTTP provides the generic transport reply. */
    bool (*trigger_turn)(void);
    /* Bounded visible-network scan for the first-setup Wi-Fi step. */
    esp_err_t (*scan)(ykv_wifi_scan_entry_t *entries, size_t max, size_t *count);
} portal_callbacks_t;

esp_err_t portal_server_start(const ykv_app_config_t *initial,
                              uint32_t initial_generation,
                              const portal_callbacks_t *callbacks);

/* True while a device-side STT capture, its STT->LLM->TTS playback pipeline or
 * a manual Voice HAT playback owns audio, so the main loop keeps WakeNet off. */
bool portal_pipeline_busy(void);

#endif

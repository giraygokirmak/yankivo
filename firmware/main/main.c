#include "app_config.h"
#include "audio.h"
#include "board.h"
#include "airplay.h"
#include "config_store.h"
#include "llm_test_store.h"
#include "memory_plan.h"
#include "portal_server.h"
#include "status_led.h"
#include "turn.h"
#include "uart_bridge.h"
#include "wake.h"
#include "wifi_mgmt.h"

#include "esp_netif_sntp.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ykv_app_config_t *g_config;
static uint32_t g_generation;
static bool g_attempt_verified;
static volatile bool g_restart_pending;
static volatile bool g_factory_pending;

static bool wifi_credentials_changed(const ykv_app_config_t *candidate)
{
    if (g_config == NULL) return true;
    return strcmp(candidate->network.ssid, g_config->network.ssid) != 0 ||
           strcmp(candidate->network.password, g_config->network.password) != 0;
}

static esp_err_t publish_config(const ykv_app_config_t *candidate, char *error, size_t size,
                                uint32_t *generation)
{
    /* Portal serialization covers the NVS writer, publication and reset arm.
     * Reconfiguration is deferred during any capture/network/play turn. */
    if (g_factory_pending || !turn_prepare_reconfigure()) {
        (void)snprintf(error, size, "turn_busy");
        return ESP_ERR_INVALID_STATE;
    }
    (void)board_set_amplifier(false);
    const bool wifi_changed = wifi_credentials_changed(candidate);
    /* Service-only changes keep an already verified Wi-Fi configuration. A new
     * or changed Wi-Fi target (or any change while unverified) is re-validated
     * in APSTA at the next boot so a failed join keeps the recovery AP open. */
    const bool keep_verified = !wifi_changed && g_attempt_verified && g_generation != 0U;
    const char *store_error = NULL;
    const ykv_config_store_status_t saved = ykv_config_store_save_stage(
        candidate, generation, &store_error);
    if (saved != YKV_CONFIG_STORE_OK) {
        (void)snprintf(error, size, "%s", store_error != NULL ? store_error : "store");
        turn_cancel_reconfigure();
        return ESP_FAIL;
    }
    const char *attempt_error = NULL;
    if (ykv_config_store_attempt_save(*generation, keep_verified, &attempt_error) !=
        YKV_CONFIG_STORE_OK) {
        /* Missing/unverified attempt fails safe into APSTA validation. */
        uart_bridge_logf("Attempt marker write failed: %s",
                         attempt_error != NULL ? attempt_error : "store");
    }
    g_restart_pending = true;
    return ESP_OK;
}

static void turn_status(turn_state_t state, esp_err_t error)
{
    /* Only numeric category/error; the LED remains undriven until VERIFY. */
    uart_bridge_logf("Turn state: %ld (%ld)", (long)state, (long)error);
}

void app_main(void)
{
    board_init_safety();
    esp_log_set_vprintf(yankivo_uart_vprintf);
    uart_bridge_init(false);
    (void)status_led_init();
    uart_bridge_logf("Yankivo product: UART STATUS only; H1 audio commands disabled");
    uart_bridge_logf("Trusted-LAN HTTP portal and plaintext NVS are explicitly accepted");
    memory_plan_log("boot");

    const esp_err_t audio_result = audio_init();
    memory_plan_log("audio-init");
    g_config = calloc(1U, sizeof(*g_config));
    if (g_config == NULL) {
        uart_bridge_logf("Configuration allocation failed: %ld", (long)ESP_ERR_NO_MEM);
        status_led_set_fatal_error(true);
        (void)board_set_amplifier(false);
        for (;;) {
            uart_bridge_poll();
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    ykv_app_config_defaults(g_config);
    const ykv_config_store_status_t loaded =
        ykv_config_store_load(g_config, &g_generation, NULL);
    if (loaded != YKV_CONFIG_STORE_OK) {
        uart_bridge_logf("No committed schema-4 configuration; opening setup AP");
        if (loaded == YKV_CONFIG_STORE_BAD_SCHEMA) {
            uart_bridge_logf("Incompatible appcfg schema; provisioning will replace it");
        }
        ykv_app_config_defaults(g_config);
        g_generation = 0U;
    }
    const bool wifi_ready = loaded == YKV_CONFIG_STORE_OK &&
                            ykv_app_config_wifi_ready(g_config);
    const bool complete = wifi_ready && ykv_app_config_complete(g_config, NULL, 0U);
    if (wifi_ready) {
        ykv_config_attempt_t attempt;
        const char *attempt_error = NULL;
        if (ykv_config_store_attempt_load(&attempt, &attempt_error) == YKV_CONFIG_STORE_OK) {
            (void)ykv_config_attempt_matches(&attempt, g_generation, &g_attempt_verified);
        } else {
            g_attempt_verified = false;
        }
    }
    const bool setup_ap = !wifi_ready || !g_attempt_verified;
    if (wifi_ready && !g_attempt_verified) {
        uart_bridge_logf("Unverified Wi-Fi configuration; APSTA validation starts");
    } else if (wifi_ready) {
        uart_bridge_logf("Verified Wi-Fi configuration generation %lu; STA-only boot",
                         (unsigned long)g_generation);
    }
    esp_err_t result = wifi_mgmt_init(g_config, setup_ap);
    if (result != ESP_OK) {
        uart_bridge_logf("Wi-Fi initialization failed: %ld", (long)result);
        status_led_set_fatal_error(true);
        (void)board_set_amplifier(false);
        /* Portal is not reached if the network driver/config backing is unavailable. */
        for (;;) {
            uart_bridge_poll();
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    if (audio_result != ESP_OK) {
        uart_bridge_logf("Audio initialization failed: %ld; portal remains available",
                         (long)audio_result);
        status_led_set_fatal_error(true);
        (void)board_set_amplifier(false);
    }
    const portal_callbacks_t callbacks = {
        .publish = publish_config,
        .trigger_turn = turn_request,
        .scan = wifi_mgmt_scan,
    };
    const esp_err_t portal_result = portal_server_start(g_config, g_generation, &callbacks);
    result = portal_result;
    if (portal_result == ESP_OK && complete && audio_result == ESP_OK) {
        result = turn_init(g_config);
    }
    /* WakeNet only needs portal, Wi-Fi readiness, audio and a valid stttest
     * record; the product turn remains gated on complete appcfg. A product
     * turn init failure must not take down the shared portal STT wake path. */
    bool wake_started = false;
    if (portal_result == ESP_OK && wifi_ready && audio_result == ESP_OK) {
        uart_bridge_logf("Wake init heap before: free=%lu largest=%lu",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        const esp_err_t wake_result = wake_init();
        uart_bridge_logf("Wake init heap after: free=%lu largest=%lu result=%ld",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                         (long)wake_result);
        memory_plan_log("portal-wake-init");
        if (wake_result == ESP_OK) {
            wake_started = true;
        } else if (result == ESP_OK) {
            result = wake_result;
        }
    }
    if (result != ESP_OK) {
        uart_bridge_logf("Product startup failed: %ld", (long)result);
        status_led_set_fatal_error(true);
        (void)board_set_amplifier(false);
    }
    /* Idle has no LED indication; wake/capture and processing transitions are
     * driven by the portal/turn workers from the accepted turn boundaries. */
    status_led_set_listening(false);
    status_led_set_processing(false);
    /* Rollback confirmation: an OTA image boots in PENDING_VERIFY. Only mark
     * it valid after portal, turn/wake initialization and audio completed and
     * the embedded WakeNet model validated. A fatal startup failure on a
     * pending image rolls back to the previous slot. */
    {
        const esp_partition_t *running = esp_ota_get_running_partition();
        esp_ota_img_states_t ota_state = ESP_OTA_IMG_UNDEFINED;
        if (running != NULL) {
            (void)esp_ota_get_state_partition(running, &ota_state);
        }
        if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
            if (result == ESP_OK && portal_result == ESP_OK &&
                audio_result == ESP_OK) {
                const esp_err_t valid = esp_ota_mark_app_valid_cancel_rollback();
                uart_bridge_logf("OTA image confirmed valid; slot=%s result=%ld",
                                 running != NULL ? running->label : "none",
                                 (long)valid);
            } else if (esp_ota_check_rollback_is_possible()) {
                uart_bridge_logf("OTA image failed startup; rolling back");
                (void)board_set_amplifier(false);
                (void)esp_ota_mark_app_invalid_rollback_and_reboot();
            } else {
                uart_bridge_logf("OTA image failed startup; no rollback slot");
            }
        }
    }
    turn_set_status(turn_status);
    /* A discovered hostname is not a provider host/default credential. It is
     * only the SNTP server for validating public HTTPS certificates. */
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    uart_bridge_logf("Free heap: %lu; largest: %lu; config generation: %lu",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                     (unsigned long)g_generation);

    int64_t boot_since = 0;
    bool attempt_persist_attempted = false;
    bool airplay_wake_active = false;
    while (true) {
        uart_bridge_poll();
        wifi_mgmt_poll();
        /* The AP closes immediately on GOT_IP; persist the verification marker
         * for the next boot so a successful join reboots STA-only. */
        if (wifi_ready && !g_attempt_verified && !attempt_persist_attempted &&
            g_generation != 0U && wifi_mgmt_sta_connected()) {
            attempt_persist_attempted = true;
            const char *attempt_error = NULL;
            if (ykv_config_store_attempt_save(g_generation, true, &attempt_error) ==
                YKV_CONFIG_STORE_OK) {
                g_attempt_verified = true;
                uart_bridge_logf("Wi-Fi join verified; generation %lu",
                                 (unsigned long)g_generation);
            } else {
                uart_bridge_logf("Verified attempt marker failed: %s",
                                 attempt_error != NULL ? attempt_error : "store");
            }
        }
        if (wifi_ready && audio_result == ESP_OK) {
            /* AirPlay-time wake word: the AirPlay player owns the audio
             * session, so the normal wake task stays disabled while AirPlay
             * media is active. A detected wake word parks AirPlay (state
             * PAUSED) and starts the usual chime + STT/follow-up flow; a
             * spoken command stops the AirPlay session, while a silent turn
             * resumes it from the paused position. */
            const bool airplay_focus = airplay_media_is_active() ||
                                       airplay_media_is_parked();
            const bool airplay_playing = airplay_media_is_playing();
            if (airplay_playing) {
                if (!airplay_wake_active) {
                    airplay_wake_active = wake_airplay_start();
                    if (!airplay_wake_active) {
                        uart_bridge_logf("AIRPLAY-WAKE: listener unavailable");
                    }
                }
            } else if (airplay_wake_active) {
                wake_airplay_stop();
                airplay_wake_active = false;
            }
            if (airplay_wake_active && portal_airplay_wake_poll()) {
                airplay_wake_active = false;
                uart_bridge_logf("AIRPLAY-WAKE: recording started from AirPlay wake");
            }
            if (wake_started && wifi_ready) {
                /* The PSRAM-stacked wake task only latches a detection; the
                 * NVS-backed STT config load and recording start run here on
                 * the main task's internal stack. */
                if (wake_take_detected()) {
                    wake_set_enabled(false);
                    if (!portal_wake_record_start()) {
                        uart_bridge_logf("WakeNet recording start refused; heap free=%lu largest=%lu",
                                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                                         (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
                    }
                }
                /* This resumes an idle listener after Wi-Fi/time acquisition
                 * and keeps it off while a recording, chain, playback,
                 * backup/restore or configuration write owns the
                 * portal/audio state. Idle is idempotent; the wake task
                 * creates/destroys its direct WakeNet model only across an
                 * eligible listening session. */
                wake_set_enabled(!turn_is_busy() && !portal_pipeline_busy() &&
                                 !airplay_focus &&
                                 portal_wake_allowed() &&
                                 wifi_mgmt_sta_connected() &&
                                 wifi_mgmt_time_synchronized());
            }
        }
        const int64_t now = esp_timer_get_time();
        if (board_is_boot_pressed()) {
            if (boot_since == 0) boot_since = now;
            if (!g_factory_pending && now - boot_since >= 30000000) {
                g_factory_pending = true;
                wake_set_enabled(false);
                uart_bridge_logf("Factory reset armed; release BOOT to erase configuration");
            }
        } else {
            boot_since = 0;
        }
        if (g_factory_pending && !board_is_boot_pressed()) {
            (void)ykv_config_store_clear(NULL);
            (void)ykv_llm_test_store_erase_all(NULL);
            (void)board_set_amplifier(false);
            esp_restart();
        }
        if (g_restart_pending) {
            /* Never reset from inside the HTTP request worker. */
            vTaskDelay(pdMS_TO_TICKS(1000));
            (void)board_set_amplifier(false);
            esp_restart();
        }
        if (portal_ota_take_restart()) {
            (void)board_set_amplifier(false);
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

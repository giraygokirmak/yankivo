idf_component_register(
    SRCS "main.c" "board.c" "audio.c" "audio_dsp.c" "uart_bridge.c"
         "app_config.c" "config_store.c" "config_store_esp.c"
         "wifi_mgmt.c" "captive_portal.c" "provisioning.c"
         "portal_server.c" "llm_client.c" "turn.c"
         "json_protocol.c" "wav.c" "wake.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "portal.html"
    REQUIRES esp_driver_i2s esp_driver_gpio esp_driver_uart esp_timer esp_system
             log heap nvs_flash esp_wifi esp_http_server esp_http_client
             esp_netif esp_event espressif__esp-sr mdns json mbedtls lwip
             esp_app_format
    PRIV_REQUIRES spi_flash esp_partition
)

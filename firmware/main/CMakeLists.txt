# The portal asset is gzip-compressed at configure time and served with
# Content-Encoding: gzip, keeping the fixed 1 MiB factory partition fit while
# portal.html stays readable/editable. Reconfigure when the source changes.
if(NOT Python3_EXECUTABLE)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
endif()
set(YKV_PORTAL_GZ "${CMAKE_CURRENT_BINARY_DIR}/portal.html.gz")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/portal.html")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c
            "import gzip,sys; open(sys.argv[2],'wb').write(gzip.compress(open(sys.argv[1],'rb').read(),9,mtime=0))"
            "${CMAKE_CURRENT_LIST_DIR}/portal.html" "${YKV_PORTAL_GZ}"
    RESULT_VARIABLE YKV_PORTAL_GZ_RESULT)
if(NOT YKV_PORTAL_GZ_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to gzip portal.html")
endif()

idf_component_register(
    SRCS "main.c" "board.c" "audio.c" "audio_dsp.c" "uart_bridge.c"
         "app_config.c" "config_store.c" "config_store_esp.c"
         "wifi_mgmt.c" "captive_portal.c" "provisioning.c"
         "portal_server.c" "llm_client.c" "turn.c"
         "llm_test_config.c" "llm_test_store.c"
         "json_protocol.c" "wav.c" "wake.c" "wake_model_info.c"
         "wake_heap_compat.c"
         "thinking_loop.c" "thinking_loop_data.c" "audio_thinking.c"
         "wake_tone.c" "wake_tone_data.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "${YKV_PORTAL_GZ}"
    REQUIRES esp_driver_i2s esp_driver_gpio esp_driver_uart esp_timer esp_system
             log heap nvs_flash esp_wifi esp_http_server esp_http_client
             esp_netif esp_event espressif__esp-sr mdns json mbedtls lwip
             esp_app_format
    PRIV_REQUIRES spi_flash esp_partition
)
# Require warnings in the product component to fail the firmware build.
target_compile_options(${COMPONENT_LIB} PRIVATE -Werror)

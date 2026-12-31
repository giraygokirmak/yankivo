# The portal asset is gzip-compressed at configure time and served with
# Content-Encoding: gzip; portal.html stays readable/editable. Reconfigure
# when the source changes.
set(YKV_PORTAL_GZ "${CMAKE_CURRENT_BINARY_DIR}/portal.html.gz")
# The selected ESP-SR WakeNet model (wn10_alexa) is packed into srmodels.bin
# at build time and embedded in the application image, so an application OTA
# updates firmware and wake model atomically. There is no model partition.
set(YKV_ESP_SR_DIR "${CMAKE_CURRENT_LIST_DIR}/../managed_components/espressif__esp-sr")
set(YKV_SRMODELS_BIN "${CMAKE_BINARY_DIR}/srmodels/srmodels.bin")
set(YKV_SRMODELS_S "${CMAKE_CURRENT_BINARY_DIR}/srmodels.bin.S")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 COMPONENTS Interpreter REQUIRED)
    endif()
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
    add_custom_command(
        OUTPUT "${YKV_SRMODELS_BIN}" "${YKV_SRMODELS_S}"
        COMMAND "${Python3_EXECUTABLE}" -B
                "${YKV_ESP_SR_DIR}/model/movemodel.py"
                -d1 "${SDKCONFIG}"
                -d2 "${YKV_ESP_SR_DIR}"
                -d3 "${CMAKE_BINARY_DIR}"
        COMMAND "${CMAKE_COMMAND}"
                -DDATA_FILE=${YKV_SRMODELS_BIN}
                -DSOURCE_FILE=${YKV_SRMODELS_S}
                -DFILE_TYPE=BINARY
                -P "${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake"
        DEPENDS "${SDKCONFIG}"
                "${YKV_ESP_SR_DIR}/model/movemodel.py"
                "${YKV_ESP_SR_DIR}/model/pack_model.py"
                "${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake"
        COMMENT "Pack and embed selected WakeNet model"
        VERBATIM)
endif()

set(YKV_WAKE_COMPAT_SRCS)
if(CONFIG_IDF_TARGET_ESP32)
    # PSRAM-less original ESP32 only; the S3 N16R8 target uses hardware PSRAM
    # and ESP-SR's prebuilt PSRAM allocations directly.
    list(APPEND YKV_WAKE_COMPAT_SRCS "wake_model_info.c" "wake_heap_compat.c")
endif()
if(CONFIG_IDF_TARGET_ESP32S3)
    # ESP-SR's WakeNet10 loader calls the IDF AES DMA backend directly; route
    # CTR to software AES because the S3 AES-DMA engine locks up during EAPOL
    # and during model decryption.
    list(APPEND YKV_WAKE_COMPAT_SRCS "esp_aes_soft_compat.c")
endif()
idf_component_register(
    SRCS "main.c" "board.c" "audio.c" "audio_dsp.c" "audio_afe.c" "uart_bridge.c"
         "app_config.c" "config_store.c" "config_store_esp.c"
         "wifi_mgmt.c" "captive_portal.c" "provisioning.c"
         "portal_server.c" "llm_client.c" "turn.c"
         "llm_test_config.c" "llm_test_store.c"
         "json_protocol.c" "ota_support.c" "wav.c" "wake.c"
         "stt_budget.c" "memory_plan.c" "log_ring.c"
         "airplay_proto.c" "airplay.c"
         "third_party/alac_impl.c"
         ${YKV_WAKE_COMPAT_SRCS}
         "thinking_loop.c" "thinking_loop_data.c" "audio_thinking.c"
         "status_led.c" "status_led_pattern.c"
         "wake_tone.c" "wake_tone_data.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "${YKV_PORTAL_GZ}"
    REQUIRES esp_driver_i2s esp_driver_gpio esp_driver_uart esp_driver_rmt esp_timer esp_system
             log heap nvs_flash esp_wifi esp_http_server esp_http_client
             esp_netif esp_event espressif__esp-sr mdns json mbedtls lwip
             esp_app_format app_update esp_driver_usb_serial_jtag
    PRIV_REQUIRES spi_flash esp_partition
)
# Require warnings in the product component to fail the firmware build.
target_compile_options(${COMPONENT_LIB} PRIVATE -Werror)
# The vendored ALAC decoder is kept verbatim and may emit warnings under the
# project's -Werror policy; keep it isolated per file.
set_source_files_properties(
    "third_party/alac_impl.c"
    PROPERTIES COMPILE_OPTIONS "-w")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    get_target_property(YKV_MAIN_TARGET_TYPE ${COMPONENT_LIB} TYPE)
    if(NOT YKV_MAIN_TARGET_TYPE STREQUAL "INTERFACE_LIBRARY")
        target_sources(${COMPONENT_LIB} PRIVATE "${YKV_SRMODELS_S}")
    endif()
    add_custom_target(ykv_srmodels_bin ALL DEPENDS "${YKV_SRMODELS_BIN}" "${YKV_SRMODELS_S}")
endif()

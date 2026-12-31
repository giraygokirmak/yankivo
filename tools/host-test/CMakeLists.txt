cmake_minimum_required(VERSION 3.16)
project(yankivo_host_tests C)

# Local development harness; never a firmware/H1/H1b hardware acceptance result.
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# configure-time compiler/linker executable checks are required for sanitizers
set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
option(YKV_HOST_SANITIZERS "Build all host tests with ASan and UBSan" ON)
option(YKV_NVS_MOCK_TEST "Build host-only mocked ESP NVS store test" ON)
set(YKV_SANITIZER_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
if(YKV_HOST_SANITIZERS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        if(MSVC)
            message(WARNING "ASan/UBSan are not provided by this MSVC test setup")
        else()
            message(FATAL_ERROR "ASan/UBSan require GNU or Clang for these host tests")
        endif()
    else()
        include(CheckCSourceCompiles)
        foreach(test_flag IN ITEMS -fsanitize=address -fsanitize=undefined)
            string(APPEND CMAKE_REQUIRED_FLAGS " ${test_flag}")
        endforeach()
        list(APPEND CMAKE_REQUIRED_LINK_OPTIONS ${YKV_SANITIZER_FLAGS})
        check_c_source_compiles("int main(void) { return 0; }" YKV_SANITIZER_RUNTIME_WORKS)
        if(NOT YKV_SANITIZER_RUNTIME_WORKS)
            message(FATAL_ERROR "ASan/UBSan requested but unavailable; use -DYKV_HOST_SANITIZERS=OFF for an explicitly unsanitized build")
        endif()
    endif()
endif()
function(ykv_test_options target)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -ffunction-sections -fdata-sections)
        if(YKV_HOST_SANITIZERS)
            target_compile_options(${target} PRIVATE ${YKV_SANITIZER_FLAGS})
            target_link_options(${target} PRIVATE ${YKV_SANITIZER_FLAGS})
        endif()
    endif()
endfunction()
set(TEST_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if(DEFINED YKV_TEST_SOURCE_DIR)
    get_filename_component(TEST_SOURCE_DIR "${YKV_TEST_SOURCE_DIR}" ABSOLUTE
                           BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
set(YKV_FROZEN_FIRMWARE_DIR "" CACHE PATH "Frozen firmware source directory")
set(FROZEN_FIRMWARE_DIR "${YKV_FROZEN_FIRMWARE_DIR}")
if(NOT FROZEN_FIRMWARE_DIR OR NOT EXISTS "${FROZEN_FIRMWARE_DIR}/app_config.c")
    message(FATAL_ERROR "Set YKV_FROZEN_FIRMWARE_DIR to the frozen firmware/main tree")
endif()
add_library(app_config_host STATIC "${FROZEN_FIRMWARE_DIR}/app_config.c")
target_include_directories(app_config_host PUBLIC "${FROZEN_FIRMWARE_DIR}/include")
ykv_test_options(app_config_host)
set(UNITY_DIR "" CACHE PATH "ESP-IDF Unity source dir; override with -DUNITY_DIR")
if(NOT UNITY_DIR)
    set(UNITY_DIR "$ENV{IDF_PATH}/components/unity/unity/src")
endif()
add_executable(test_audio_dsp
    "${TEST_SOURCE_DIR}/test_audio_dsp.c"
    "${FROZEN_FIRMWARE_DIR}/audio_dsp.c"
    "${TEST_SOURCE_DIR}/kissfft/kiss_fft.c"
    "${TEST_SOURCE_DIR}/kissfft/kiss_fftr.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_audio_dsp PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${TEST_SOURCE_DIR}/kissfft"
    "${UNITY_DIR}"
)
ykv_test_options(test_audio_dsp)
if(NOT MSVC)
    target_link_libraries(test_audio_dsp PRIVATE m)
endif()
add_executable(test_portal_config
    "${TEST_SOURCE_DIR}/test_portal_config.c"
    "${FROZEN_FIRMWARE_DIR}/config_store.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_portal_config PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${UNITY_DIR}"
)
ykv_test_options(test_portal_config)
target_link_libraries(test_portal_config PRIVATE app_config_host)
file(TO_CMAKE_PATH "${FROZEN_FIRMWARE_DIR}/portal.html" YKV_PORTAL_HTML_PATH)
add_executable(test_provisioning
    "${TEST_SOURCE_DIR}/test_provisioning.c"
    "${FROZEN_FIRMWARE_DIR}/provisioning.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_provisioning PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${UNITY_DIR}"
)
target_compile_definitions(test_provisioning PRIVATE
    YKV_PORTAL_HTML="${YKV_PORTAL_HTML_PATH}"
)
ykv_test_options(test_provisioning)
add_executable(test_ota_support
    "${TEST_SOURCE_DIR}/test_ota_support.c"
    "${FROZEN_FIRMWARE_DIR}/ota_support.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_ota_support PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${UNITY_DIR}"
)
ykv_test_options(test_ota_support)
enable_testing()
add_executable(test_status_led_pattern
    "${TEST_SOURCE_DIR}/test_status_led_pattern.c"
    "${FROZEN_FIRMWARE_DIR}/status_led_pattern.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_status_led_pattern PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${UNITY_DIR}"
)
ykv_test_options(test_status_led_pattern)
add_test(NAME audio_dsp COMMAND test_audio_dsp)
add_test(NAME portal_config COMMAND test_portal_config)
add_test(NAME provisioning COMMAND test_provisioning)
add_test(NAME ota_support COMMAND test_ota_support)
add_test(NAME status_led_pattern COMMAND test_status_led_pattern)

add_executable(test_airplay_proto
    "${TEST_SOURCE_DIR}/test_airplay_proto.c"
    "${FROZEN_FIRMWARE_DIR}/airplay_proto.c"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_airplay_proto PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${UNITY_DIR}"
)
ykv_test_options(test_airplay_proto)
add_test(NAME airplay_proto COMMAND test_airplay_proto)

set(CJSON_SOURCE "" CACHE FILEPATH "cJSON implementation used only by protocol host tests")
if(NOT CJSON_SOURCE)
    message(FATAL_ERROR "Set CJSON_SOURCE to the approved IDF-compatible cJSON.c explicitly")
endif()
if(NOT EXISTS "${CJSON_SOURCE}")
    message(FATAL_ERROR "Set -DCJSON_SOURCE to an IDF-compatible cJSON.c for protocol tests")
endif()
add_executable(test_product_protocol
    "${TEST_SOURCE_DIR}/test_product_protocol.c"
    "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
    "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
    "${FROZEN_FIRMWARE_DIR}/app_config.c"
    "${FROZEN_FIRMWARE_DIR}/wav.c"
    "${FROZEN_FIRMWARE_DIR}/thinking_loop.c"
    "${FROZEN_FIRMWARE_DIR}/thinking_loop_data.c"
    "${FROZEN_FIRMWARE_DIR}/wake_tone.c"
    "${FROZEN_FIRMWARE_DIR}/wake_tone_data.c"
    "${CJSON_SOURCE}"
)
target_include_directories(test_product_protocol PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${TEST_SOURCE_DIR}"
)
ykv_test_options(test_product_protocol)
add_test(NAME product_protocol COMMAND test_product_protocol)

add_executable(test_llm_test_config
    "${TEST_SOURCE_DIR}/test_llm_test_config.c"
    "${TEST_SOURCE_DIR}/alloc_budget.c"
    "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
    "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
    "${CJSON_SOURCE}"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_llm_test_config PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${IDF_PATH}/components/json/cJSON"
    "${UNITY_DIR}"
)
ykv_test_options(test_llm_test_config)
target_compile_definitions(test_llm_test_config PRIVATE YKV_TEST_ALLOC_BUDGET_WRAP=1)
if(NOT MSVC)
    target_link_options(test_llm_test_config PRIVATE
        -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free)
endif()
target_link_libraries(test_llm_test_config PRIVATE app_config_host)
add_test(NAME llm_test_config COMMAND test_llm_test_config)

# Extract the production speech callback verbatim. The tiny host ring and timer
# stubs exercise both initial/follow-up modes at the actual 6 s boundary; the
# extractor also enforces real playback-finish-before-DONE source sequencing.
set(FOLLOWUP_EXTRACTOR "${TEST_SOURCE_DIR}/extract_followup_timing.py")
set(FOLLOWUP_PORTAL_SOURCE "${FROZEN_FIRMWARE_DIR}/portal_server.c")
set(FOLLOWUP_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/followup_timing.inc")
if(NOT EXISTS "${FOLLOWUP_EXTRACTOR}")
    message(FATAL_ERROR "Follow-up production extractor is missing")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(
    OUTPUT "${FOLLOWUP_GENERATED}"
    COMMAND "${Python3_EXECUTABLE}" -B "${FOLLOWUP_EXTRACTOR}"
            "${FOLLOWUP_PORTAL_SOURCE}" "${FOLLOWUP_GENERATED}"
    DEPENDS "${FOLLOWUP_PORTAL_SOURCE}" "${FOLLOWUP_EXTRACTOR}"
    VERBATIM
)
add_executable(test_llm_test_followup
    "${TEST_SOURCE_DIR}/test_llm_test_followup.c"
    "${FOLLOWUP_GENERATED}"
    "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
    "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
    "${FROZEN_FIRMWARE_DIR}/app_config.c"
    "${CJSON_SOURCE}"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_llm_test_followup PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${FROZEN_FIRMWARE_DIR}/include"
    "${IDF_PATH}/components/json/cJSON"
    "${UNITY_DIR}"
)

ykv_test_options(test_llm_test_followup)
add_test(NAME llm_test_followup COMMAND test_llm_test_followup)

add_executable(test_llm_test_followup_extra
    "${TEST_SOURCE_DIR}/test_llm_test_followup_extra.c"
    "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
    "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
    "${FROZEN_FIRMWARE_DIR}/app_config.c"
    "${CJSON_SOURCE}"
)
target_include_directories(test_llm_test_followup_extra PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${IDF_PATH}/components/json/cJSON"
)
ykv_test_options(test_llm_test_followup_extra)
add_test(NAME llm_test_followup_extra COMMAND test_llm_test_followup_extra)

add_executable(test_llm_client_bounds
    "${TEST_SOURCE_DIR}/test_llm_client_bounds.c"
    "${YKV_HTTP_READER_SOURCE}"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_llm_client_bounds PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${FROZEN_FIRMWARE_DIR}"
    "${TEST_SOURCE_DIR}/http_stubs"
    "${TEST_SOURCE_DIR}"
    "${IDF_PATH}/components/esp_common/include"
    "${UNITY_DIR}"
)
# Reader source is generated verbatim from frozen production read_response().
ykv_test_options(test_llm_client_bounds)
target_link_options(test_llm_client_bounds PRIVATE -Wl,--gc-sections)
add_test(NAME llm_client_bounds COMMAND test_llm_client_bounds)

# Full production STT test-panel path against a mocked esp_http_client: header
# values (multipart Content-Type vs JSON Accept), streamed body length and error
# mapping. No socket, TLS session or provider is involved.
add_executable(test_llm_client_transport
    "${TEST_SOURCE_DIR}/test_llm_client_transport.c"
    "${FROZEN_FIRMWARE_DIR}/llm_client.c"
    "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
    "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
    "${FROZEN_FIRMWARE_DIR}/wav.c"
    "${FROZEN_FIRMWARE_DIR}/app_config.c"
    "${CJSON_SOURCE}"
    "${UNITY_DIR}/unity.c"
)
target_include_directories(test_llm_client_transport PRIVATE
    "${FROZEN_FIRMWARE_DIR}/include"
    "${TEST_SOURCE_DIR}/http_stubs"
    "${TEST_SOURCE_DIR}"
    "${IDF_PATH}/components/json/cJSON"
    "${IDF_PATH}/components/esp_common/include"
    "${UNITY_DIR}"
)
ykv_test_options(test_llm_client_transport)
add_test(NAME llm_client_transport COMMAND test_llm_client_transport)

# Explicitly opt-in device-store mock. It validates sequencing and corruption
# rejection, not physical flash write atomicity, power cuts or H1 acceptance.
if(YKV_NVS_MOCK_TEST)
    if(NOT IDF_PATH)
        message(FATAL_ERROR "Set IDF_PATH to the ESP-IDF include root for the NVS mock")
    endif()
    add_executable(test_config_store_esp
        "${TEST_SOURCE_DIR}/test_config_store_esp.c"
        "${TEST_SOURCE_DIR}/nvs_mock.c"
        "${FROZEN_FIRMWARE_DIR}/config_store_esp.c"
        "${FROZEN_FIRMWARE_DIR}/config_store.c"
        "${UNITY_DIR}/unity.c"
    )
    target_compile_definitions(test_config_store_esp PRIVATE YKV_HOST_NVS_MOCK=1)
    target_include_directories(test_config_store_esp BEFORE PRIVATE "${TEST_SOURCE_DIR}")
    target_include_directories(test_config_store_esp PRIVATE
        "${FROZEN_FIRMWARE_DIR}/include"
        "${UNITY_DIR}"
        "${TEST_SOURCE_DIR}"
        "${IDF_PATH}/components/esp_common/include"
        "${IDF_PATH}/components/spi_flash/include"
        "${IDF_PATH}/components/hal/include"
        "${IDF_PATH}/components/soc/include"
        "${IDF_PATH}/components/soc/esp32/include"
        "${IDF_PATH}/components/esp_hw_support/include"
        "${IDF_PATH}/components/esp_rom/include"
        "${IDF_PATH}/components/freertos/FreeRTOS-Kernel/include"
        "${IDF_PATH}/components/freertos/esp_additions/include"
        "${TEST_SOURCE_DIR}"
        "${IDF_PATH}/components/esp_rom/include"
        "${IDF_PATH}/components/esp_partition/include"
        "${TEST_SOURCE_DIR}"
    )
    ykv_test_options(test_config_store_esp)
    target_link_libraries(test_config_store_esp PRIVATE app_config_host)
    add_test(NAME config_store_esp_mock COMMAND test_config_store_esp)

    add_executable(test_llm_test_store
        "${TEST_SOURCE_DIR}/test_llm_test_store.c"
        "${TEST_SOURCE_DIR}/alloc_budget.c"
        "${TEST_SOURCE_DIR}/nvs_mock.c"
        "${FROZEN_FIRMWARE_DIR}/llm_test_store.c"
        "${FROZEN_FIRMWARE_DIR}/llm_test_config.c"
        "${FROZEN_FIRMWARE_DIR}/json_protocol.c"
        "${FROZEN_FIRMWARE_DIR}/config_store_esp.c"
        "${FROZEN_FIRMWARE_DIR}/config_store.c"
        "${CJSON_SOURCE}"
        "${UNITY_DIR}/unity.c"
    )
    target_compile_definitions(test_llm_test_store PRIVATE YKV_HOST_NVS_MOCK=1)
    target_include_directories(test_llm_test_store BEFORE PRIVATE "${TEST_SOURCE_DIR}")
    target_include_directories(test_llm_test_store PRIVATE
        "${FROZEN_FIRMWARE_DIR}/include"
        "${IDF_PATH}/components/json/cJSON"
        "${UNITY_DIR}"
        "${TEST_SOURCE_DIR}"
        "${IDF_PATH}/components/esp_common/include"
        "${IDF_PATH}/components/spi_flash/include"
        "${IDF_PATH}/components/hal/include"
        "${IDF_PATH}/components/soc/include"
        "${IDF_PATH}/components/soc/esp32/include"
        "${IDF_PATH}/components/esp_hw_support/include"
        "${IDF_PATH}/components/esp_rom/include"
        "${IDF_PATH}/components/freertos/FreeRTOS-Kernel/include"
        "${IDF_PATH}/components/freertos/esp_additions/include"
        "${IDF_PATH}/components/esp_partition/include"
    )
    ykv_test_options(test_llm_test_store)
    target_compile_definitions(test_llm_test_store PRIVATE YKV_TEST_ALLOC_BUDGET_WRAP=1)
    if(NOT MSVC)
        target_link_options(test_llm_test_store PRIVATE
            -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free)
    endif()
    target_link_libraries(test_llm_test_store PRIVATE app_config_host)
    add_test(NAME llm_test_store_mock COMMAND test_llm_test_store)
endif()

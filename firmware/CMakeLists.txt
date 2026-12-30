# Phase1 image. Wi-Fi, NVS, HTTP portal and WakeNet are intentional.
cmake_minimum_required(VERSION 3.16)
# The factory partition is fixed at 1 MiB. IDF supplies the final -Os later;
# add GCC LTO objects without replacing assertion or warning configuration.
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
# The registry-verified generated dependency directory is supplied by the
# approved D-drive build wrapper; product sources never move into it.
set(EXTRA_COMPONENT_DIRS "$ENV{YANKIVO_MANAGED_COMPONENTS}")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Optional local build-only shim. It reads locally validated managed
# manifests when the component manager is disabled; ordinary builds do not
# silently use this internal-IDF compatibility wrapper.
if(YANKIVO_OFFLINE_REQUIREMENTS_SHIM)
    include("${YANKIVO_OFFLINE_REQUIREMENTS_SHIM}")
endif()
idf_build_set_property(MINIMAL_BUILD ON)
project(yankivo)
# Check LTO support only after project() has enabled the C/CXX compilers.
include(CheckIPOSupported)
check_ipo_supported(RESULT YANKIVO_IPO OUTPUT YANKIVO_IPO_CHECK LANGUAGES C CXX)
if(NOT YANKIVO_IPO)
    message(FATAL_ERROR "GCC LTO is required: ${YANKIVO_IPO_CHECK}")
endif()
if(NOT CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE OR NOT CONFIG_ESPTOOLPY_FLASHMODE_QIO)
    message(FATAL_ERROR "Product assertions and QIO runtime mode are required")
endif()
if(NOT BOOTLOADER_BUILD AND NOT CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    message(FATAL_ERROR "The fixed-partition product build requires MinSizeRel")
endif()
# CMAKE_INTERPROCEDURAL_OPTIMIZATION_<CONFIG> initializes a target only when
# it is created. A vendor project() may clear CMAKE_BUILD_TYPE after that
# initialization, so apply the supported LTO property to the already-created
# application targets recursively, in the product source only. Functions (not
# if-blocks) give the recursive directory walk its own variable scope.
function(yankivo_apply_lto_to_directory source_directory)
    # IDF linker fragments place selected archive members in IRAM (or DRAM)
    # by object-file name. Slim LTO merges those objects into ltrans*.o
    # partitions, so the fragment no longer matches and cache-disabled code
    # can end up in flash. Keep matching source files as ordinary objects.
    set(no_lto_objects)
    set(no_lto_all FALSE)
    set(linker_fragments "${source_directory}/linker.lf")
    if(EXISTS "${linker_fragments}")
        file(STRINGS "${linker_fragments}" fragment_lines)
        foreach(fragment_line IN LISTS fragment_lines)
            string(REGEX REPLACE "#.*$" "" fragment_line "${fragment_line}")
            if(fragment_line MATCHES "\\(noflash")
                string(REGEX MATCH "^[ \t]*[^ \t]+" fragment_entry "${fragment_line}")
                string(REGEX REPLACE "^[ \t]+" "" fragment_entry "${fragment_entry}")
                string(REGEX REPLACE ":.*$" "" fragment_object "${fragment_entry}")
                if(fragment_object STREQUAL "*")
                    set(no_lto_all TRUE)
                elseif(NOT fragment_object STREQUAL "")
                    list(APPEND no_lto_objects "${fragment_object}")
                endif()
            endif()
        endforeach()
    endif()
    get_property(target_names DIRECTORY "${source_directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target_name IN LISTS target_names)
        get_target_property(target_kind "${target_name}" TYPE)
        if(NOT target_kind STREQUAL "INTERFACE_LIBRARY" AND NOT target_kind STREQUAL "UTILITY")
            get_target_property(target_imported "${target_name}" IMPORTED)
            if(NOT target_imported)
                set_property(TARGET "${target_name}" PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
                # Vendor subprojects (for example mbedtls's own CMakeLists) set
                # an old policy baseline that makes CMake ignore the IPO target
                # property there. Explicit flags give those C/C++ targets the
                # same slim LTO objects without editing vendor sources.
                get_target_property(target_sources "${target_name}" SOURCES)
                set(has_native FALSE)
                foreach(source_name IN LISTS target_sources)
                    if(source_name MATCHES "\\.(c|cc|cpp|cxx)$")
                        set(has_native TRUE)
                    endif()
                endforeach()
                if(has_native)
                    target_compile_options("${target_name}" PRIVATE "-flto=auto" "-fno-fat-lto-objects")
                    if(no_lto_all)
                        target_compile_options("${target_name}" PRIVATE "-fno-lto")
                    elseif(no_lto_objects)
                        foreach(source_name IN LISTS target_sources)
                            if(source_name MATCHES "\\.(c|cc|cpp|cxx)$")
                                get_filename_component(source_base "${source_name}" NAME_WE)
                                if(source_base IN_LIST no_lto_objects)
                                    set_source_files_properties("${source_name}" DIRECTORY "${source_directory}"
                                        PROPERTIES COMPILE_OPTIONS "-fno-lto")
                                endif()
                            endif()
                        endforeach()
                    endif()
                endif()
            endif()
        endif()
    endforeach()
    get_property(children DIRECTORY "${source_directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        yankivo_apply_lto_to_directory("${child}")
    endforeach()
endfunction()
yankivo_apply_lto_to_directory("${CMAKE_SOURCE_DIR}")
get_target_property(YANKIVO_EVEREST_LTO everest INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL)
if(NOT YANKIVO_EVEREST_LTO)
    message(FATAL_ERROR "Recursive LTO target property did not reach Everest")
endif()
get_target_property(YANKIVO_EVEREST_OPTIONS everest COMPILE_OPTIONS)
if(NOT "-flto=auto" IN_LIST YANKIVO_EVEREST_OPTIONS)
    message(FATAL_ERROR "Explicit LTO compile option did not reach Everest")
endif()
# IDF adds -fno-lto in its root. Do not remove it: this opt-in must put -flto
# after that existing option on the actual application ELF link command.
target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE "-flto")
# IDF v5.4.1 + the local DRAM_CONST_ATTR/DRAM_STR patch leaves a few IDF
# translation units with writable const-pointer variables in .dram1c.0 next to
# read-only DRAM_STR arrays. GCC 14 global LTO merges them into one LTRANS
# object and rejects the section type conflict on ESP32-S3 (task_wdt.c and
# flash_ops.c failures). Keep these IDF components non-LTO on S3 only; product
# code and the remaining components still use LTO.
if(CONFIG_IDF_TARGET_ESP32S3)
    foreach(ykv_no_lto_component IN ITEMS esp_system esp_hw_support esp_mm)
        idf_component_get_property(ykv_no_lto_lib ${ykv_no_lto_component} COMPONENT_LIB)
        if(TARGET ${ykv_no_lto_lib})
            set_property(TARGET ${ykv_no_lto_lib} PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL OFF)
            target_compile_options(${ykv_no_lto_lib} PRIVATE "-fno-lto")
        endif()
    endforeach()
endif()
# The PSRAM-less ESP32 compatibility wrappers are not linked on the
# ESP32-S3-DevKitC-1 N16R8 target: its 8 MB Octal PSRAM satisfies ESP-SR's
# MALLOC_CAP_SPIRAM allocations directly. Keep them for an esp32 build only.
if(CONFIG_IDF_TARGET_ESP32)
    # The prebuilt ESP-SR hufzip flash_model_info() allocates info_str from
    # MALLOC_CAP_SPIRAM, which cannot work on this PSRAM-less ESP32. Redirect its
    # calls to the product internal-heap parser in wake_model_info.c.
    target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE "-Wl,--wrap=flash_model_info"
        "-Wl,--undefined=__wrap_flash_model_info")
    # ESP-SR MFCC options request PSRAM-first aligned buffers; on this PSRAM-less
    # ESP32 redirect that allocation capability to internal heap (wake_heap_compat.c).
    target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE "-Wl,--wrap=heap_caps_aligned_alloc"
        "-Wl,--undefined=__wrap_heap_caps_aligned_alloc")
endif()
if(CONFIG_IDF_TARGET_ESP32S3)
    # ESP-SR's WakeNet10 model loader calls esp_aes_crypt_ctr() directly. IDF's
    # S3 AES-DMA backend locks up in esp_aes_wait_dma_done(); use the mbedTLS
    # software CTR implementation for model decryption (esp_aes_soft_compat.c).
    target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE "-Wl,--wrap=esp_aes_crypt_ctr"
        "-Wl,--undefined=__wrap_esp_aes_crypt_ctr")
endif()

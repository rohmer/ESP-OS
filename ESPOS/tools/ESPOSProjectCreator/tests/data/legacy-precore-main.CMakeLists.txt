idf_build_get_property(espos_build_dir BUILD_DIR)
idf_build_get_property(espos_target IDF_TARGET)
include("${espos_build_dir}/generated/espos_components.cmake")

if(ESPOS_PROFILE STREQUAL "minimal")
    set(espos_main_sources "minimal.cpp")
    set(espos_main_requires freertos log esp_system)
else()
    set(espos_main_sources "main.cpp")
    set(espos_main_requires Configuration esp_system ngram_trie task_scheduler)
endif()

if(ESPOS_USE_WIFI)
    list(APPEND espos_main_sources "OOBE_AP.cpp")
    list(APPEND espos_main_requires esp_event esp_http_server esp_netif esp_wifi nvs_flash)
endif()
if(ESPOS_USE_LVGL)
    list(APPEND espos_main_requires Keyboard lvgl)
endif()

idf_component_register(SRCS ${espos_main_sources}
                    INCLUDE_DIRS "."
                    PRIV_REQUIRES ${espos_main_requires})

if(ESPOS_USE_WIFI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_USE_WIFI=1)
endif()

if(ESPOS_USE_LVGL AND espos_target STREQUAL "esp32p4")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_START_KEYBOARD=1)
endif()

# QEMU uses the same application keyboard startup with a virtual display port.
if(ESPOS_QEMU_DISPLAY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_START_KEYBOARD=1)
endif()

if(CMAKE_BUILD_EARLY_EXPANSION)
    # Configuration is unavailable during dependency/Kconfig discovery.
    idf_component_register(PRIV_REQUIRES esp_trace esp_timer esp_hw_support freertos)
    return()
endif()
if(NOT CONFIG_ESPOS_TRACE_ENABLE)
    idf_component_register()
    return()
endif()

if(NOT CONFIG_ESP_TRACE_LIB_EXTERNAL OR NOT CONFIG_FREERTOS_USE_TRACE_FACILITY)
    message(FATAL_ERROR "ESP-OS trace requires ESP_TRACE_LIB_EXTERNAL=y and FREERTOS_USE_TRACE_FACILITY=y (ESP-IDF 6.1+).")
endif()
if(CONFIG_ESP_TRACE_LIB_SYSVIEW OR CONFIG_ESP_TRACE_LIB_RAW)
    message(FATAL_ERROR "ESP-OS trace must be the only ESP-IDF trace encoder.")
endif()

idf_component_register(SRCS "src/trace_recorder.c" "src/trace_capture.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       PRIV_REQUIRES esp_trace esp_timer esp_hw_support freertos
                       WHOLE_ARCHIVE TRUE)

# FreeRTOSConfig.h asks the SDK for esp_trace_freertos_impl.h before FreeRTOS
# types exist. Mirror the official SDK external-encoder example's propagation.
idf_component_get_property(freertos_lib freertos COMPONENT_LIB)
target_include_directories(${freertos_lib} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/include")

# Existing generated projects preserve their main source. Start the configured
# worker in a normal task without requiring users to edit that source.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=app_main")

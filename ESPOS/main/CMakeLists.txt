idf_build_get_property(espos_build_dir BUILD_DIR)
idf_build_get_property(espos_target IDF_TARGET)
include("${espos_build_dir}/generated/espos_components.cmake")
# ESPOS_ASPECT_STARTUP v1

if(ESPOS_PROFILE STREQUAL "minimal")
    set(espos_main_sources "minimal.cpp")
    set(espos_main_requires freertos log esp_system)
else()
    set(espos_main_sources "main.cpp")
    set(espos_main_requires Configuration esp_system ngram_trie task_scheduler)
endif()

list(APPEND espos_main_sources "Startup.cpp" "StartupPlan.cpp" "StartupProgress.cpp")
list(APPEND espos_main_requires cron_scheduler aspect)

# ESPOS_OPTIONAL_CORE_LIBRARIES v1
# main explicitly depends on optional libraries so minimal builds retain their
# public headers and sources without enabling unrelated networking services.
# ESPOS_APPLICATION_LIBRARIES v1
foreach(component IN ITEMS core_mqtt core_mqtt_agent core_sntp core_json core_pkcs11
                           task_scheduler grasp vault amqp coap dds lwm2m websocket esphome_api ddns upnp mqtt mqtt_agent fat_filesystem sntp ota_manager runtime_settings diagnostics app_state mdns_service http_service mqtt_outbox)
    string(TOUPPER "${component}" option)
    if(ESPOS_USE_${option})
        list(APPEND espos_main_requires "${component}")
    endif()
endforeach()
if(ESPOS_CONFIGURED_FAT_STORAGE)
    list(APPEND espos_main_requires espos_fat_storage)
endif()

if(ESPOS_USE_WIFI)
    list(APPEND espos_main_sources "OOBE_AP.cpp")
    list(APPEND espos_main_requires esp_event esp_http_server esp_netif esp_wifi nvs_flash)
endif()
if(ESPOS_CONFIGURED_NETWORK_SERVICES)
    list(APPEND espos_main_sources "NetworkServices.cpp")
    list(APPEND espos_main_requires esp_netif esp_hw_support esp_timer)
endif()
if(ESPOS_CONFIGURED_MQTT)
    list(APPEND espos_main_sources "MqttStartup.cpp")
    list(APPEND espos_main_requires esp_netif esp_wifi esp_event esp_timer esp_hw_support)
endif()
if(ESPOS_CONFIGURED_OPTIONAL_SERVICES)
    list(APPEND espos_main_sources "OptionalServices.cpp")
    list(APPEND espos_main_requires esp_event esp_timer esp_netif nvs_flash)
endif()
if(ESPOS_USE_LVGL)
    list(APPEND espos_main_requires Keyboard lvgl)
endif()
if(ESPOS_USE_TRACE)
    list(APPEND espos_main_requires espos_trace)
endif()

idf_component_register(SRCS ${espos_main_sources}
                    INCLUDE_DIRS "."
                    PRIV_INCLUDE_DIRS "${espos_build_dir}/generated"
                    PRIV_REQUIRES ${espos_main_requires})
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
if(ESPOS_CONFIGURED_OPTIONAL_SERVICES)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_CONFIGURED_OPTIONAL_SERVICES=1)
endif()
# ESPOS_SNTP_CONFIGURATION v1
if(ESPOS_CONFIGURED_SNTP)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_CONFIGURED_SNTP=1)
endif()
# ESPOS_NETWORK_SERVICES_CONFIGURATION v1
if(ESPOS_CONFIGURED_NETWORK_SERVICES)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_CONFIGURED_NETWORK_SERVICES=1)
endif()
# ESPOS_MQTT_CONFIGURATION v1
if(ESPOS_CONFIGURED_MQTT)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_CONFIGURED_MQTT=1)
endif()
if(ESPOS_PROFILE STREQUAL "full")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_STARTUP_FULL=1)
    if(ESPOS_NGRAM_BENCH_CASES)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_STARTUP_BENCHMARK=1)
    endif()
endif()
if(ESPOS_USE_TRACE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_STARTUP_TRACE=1)
    if(ESPOS_TRACE_STREAM)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_STARTUP_TRACE_STREAM=1)
    endif()
endif()
if(ESPOS_CONFIGURED_FAT_STORAGE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_STARTUP_FAT_STORAGE=1)
endif()

if(ESPOS_USE_WIFI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_USE_WIFI=1)
endif()

if(ESPOS_QEMU_DISPLAY AND (NOT espos_target STREQUAL "esp32s3" OR NOT ESPOS_USE_LVGL OR NOT ESPOS_PROFILE STREQUAL "full"))
    message(FATAL_ERROR "The QEMU keyboard display requires ESP32-S3, the full profile and LVGL")
endif()
# ESPOS_LVGL_DISPLAY_SETUP v1
# All selected ports share the same boot/UI lifecycle, including application
# supplied callbacks on custom boards. Hardware selection belongs to Keyboard.
if(ESPOS_PROFILE STREQUAL "full" AND ESPOS_USE_LVGL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_START_KEYBOARD=1)
endif()

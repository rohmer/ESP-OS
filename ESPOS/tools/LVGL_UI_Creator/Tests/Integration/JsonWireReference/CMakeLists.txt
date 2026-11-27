cmake_minimum_required(VERSION 3.24)
project(JsonWireReference LANGUAGES C CXX)
get_filename_component(CREATOR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
add_subdirectory("${CREATOR}/LVSerial/Device" device)
add_executable(JsonWireReference Main.cpp
    "${CREATOR}/LVSerial/Serialization/Protobuf.cpp"
    "${CREATOR}/LVSerial/Serialization/FontData.cpp"
    "${CREATOR}/LVSerial/Serialization/ProjectTries.cpp"
    "${CREATOR}/LVSerial/Serialization/Base64.cpp"
    "${CREATOR}/LVSerial/Serialization/Xml.cpp")
target_compile_features(JsonWireReference PRIVATE cxx_std_17)
option(JSON_WIRE_REFERENCE_ARDUINO "Check the Arduino-ESP32 macro combination without Grasp" OFF)
if(JSON_WIRE_REFERENCE_ARDUINO)
    # LVGL's public header also sees ESP_PLATFORM. This host-only probe has no
    # ESP SDK; its explicit lv_conf supplies all feature configuration instead.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/host-kconfig.h" "#pragma once\n")
    target_compile_definitions(JsonWireReference PRIVATE ESP_PLATFORM=1 ARDUINO=10819 LV_KCONFIG_IGNORE=1
        LV_CONF_KCONFIG_EXTERNAL_INCLUDE="${CMAKE_CURRENT_BINARY_DIR}/host-kconfig.h")
endif()
target_compile_definitions(JsonWireReference PRIVATE
    LV_CONF_PATH="${CREATOR}/3rdParty/LVGL/lv_conf_v9.h"
    LVSERIAL_MINIMAL_RUNTIME=1 LVSERIAL_EMBEDDED_RUNTIME=1
    LVSERIAL_USE_XML=1 LVSERIAL_USE_ADVANCED_KEYBOARD=0
    LVSERIAL_USE_ADVANCED_KEYBOARD_PREDICTION=0)
target_include_directories(JsonWireReference PRIVATE "${CREATOR}/LVSerial" "${CREATOR}/3rdParty/LVGL")
target_link_libraries(JsonWireReference PRIVATE LVSerialDevice)
if(MSVC)
    target_compile_options(JsonWireReference PRIVATE /utf-8 /Zc:__cplusplus)
endif()
enable_testing()
add_test(NAME JsonWireReference COMMAND JsonWireReference "${CMAKE_CURRENT_BINARY_DIR}/reference")

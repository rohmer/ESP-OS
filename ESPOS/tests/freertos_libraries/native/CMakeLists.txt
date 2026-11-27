cmake_minimum_required(VERSION 3.24)
project(ESPOSCoreProtocolTests LANGUAGES C CXX)
set(root "${CMAKE_CURRENT_LIST_DIR}/../../../third_party/freertos_libraries/components")
include("${root}/core_mqtt/upstream/mqttFilePaths.cmake")
include("${root}/core_mqtt_agent/upstream/mqttAgentFilePaths.cmake")
include("${root}/core_sntp/upstream/coreSntpFilePaths.cmake")
add_executable(core_protocol_tests Main.cpp ${MQTT_SOURCES} ${MQTT_SERIALIZER_SOURCES}
    ${MQTT_AGENT_SOURCES} ${CORE_SNTP_SOURCES} "${root}/core_json/upstream/source/core_json.c")
target_include_directories(core_protocol_tests PRIVATE ${MQTT_INCLUDE_PUBLIC_DIRS}
    ${MQTT_AGENT_INCLUDE_PUBLIC_DIRS} ${CORE_SNTP_INCLUDE_PUBLIC_DIRS}
    "${root}/core_json/upstream/source/include" "${root}/core_mqtt/include"
    "${root}/core_mqtt_agent/include" "${root}/core_sntp/include")
target_compile_features(core_protocol_tests PRIVATE cxx_std_17 c_std_99)
if(MSVC)
    target_compile_options(core_protocol_tests PRIVATE /utf-8)
endif()
enable_testing()
add_test(NAME ESPOSCoreProtocols COMMAND core_protocol_tests)

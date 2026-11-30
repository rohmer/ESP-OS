cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(NOT IDF_VERSION_MAJOR EQUAL 6 OR NOT IDF_VERSION_MINOR EQUAL 1 OR NOT IDF_VERSION_PATCH EQUAL 1)
    message(FATAL_ERROR "The network service compile fixture is pinned to ESP-IDF 6.1.1")
endif()
get_filename_component(ESPOS_NETWORK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(EXTRA_COMPONENT_DIRS
    "${ESPOS_NETWORK_ROOT}/third_party/freertos"
    "${ESPOS_NETWORK_ROOT}/components/grasp"
    "${ESPOS_NETWORK_ROOT}/components/task_scheduler"
    "${ESPOS_NETWORK_ROOT}/components/mqtt"
    "${ESPOS_NETWORK_ROOT}/components/mqtt_agent"
    "${ESPOS_NETWORK_ROOT}/components/mqtt_outbox"
    "${ESPOS_NETWORK_ROOT}/components/http_service"
    "${ESPOS_NETWORK_ROOT}/components/mdns_service"
    "${ESPOS_NETWORK_ROOT}/components/mdns_service/vendor/mdns")
set(COMPONENTS main)
idf_build_set_property(MINIMAL_BUILD ON)
project(ESPOSNetworkServicesCompile)

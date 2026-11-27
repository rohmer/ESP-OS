cmake_minimum_required(VERSION 3.22)
get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
# Exercise the real Drivers component and its transitive SDK dependencies without
# opening any user project or downloading optional I2C sensor packages.
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(WRITE "${CMAKE_BINARY_DIR}/generated/espos_components.cmake"
    "set(ESPOS_DRIVER_SOURCES)\nset(ESPOS_USE_SPARKFUN_GNSS OFF)\nset(ESPOS_USE_BME680 OFF)\n")
set(EXTRA_COMPONENT_DIRS "${ESPOS_ROOT}/components/Drivers")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(espos_peripheral_contract)

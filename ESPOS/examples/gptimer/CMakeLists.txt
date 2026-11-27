cmake_minimum_required(VERSION 3.22)
get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(espos_gptimer_example)

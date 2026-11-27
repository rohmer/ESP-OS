cmake_minimum_required(VERSION 3.24)
get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(UI_CREATOR_ROOT "${ESPOS_ROOT}/tools/LVGL_UI_Creator")
set(EXTRA_COMPONENT_DIRS
    "${ESPOS_ROOT}/components/grasp"
    "${ESPOS_ROOT}/third_party/AdvancedKeyboard")
set(ADVKBD_BUNDLED_MODELS none CACHE STRING "No model registry needed by allocation tests")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(espos_json_ui_contract)

cmake_minimum_required(VERSION 3.22)
set(EXTRA_COMPONENT_DIRS "../../../components/runtime_settings" "../../../components/diagnostics"
    "../../../components/ota_manager" "../../../components/app_state" "../../../components/grasp")
set(ESPOS_USE_LVGL ON)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(ESPOS_USE_LVGL ON)
project(platform_services_smoke)

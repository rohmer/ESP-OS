# The cached checkout contains the complete LVGL sources/Kconfig but omits
# examples and demos. Upstream esp.cmake lists those missing include directories
# unconditionally, so register the same source tree through this fixture shim.
get_filename_component(lvgl_source "${CMAKE_CURRENT_LIST_DIR}/../../../../../tools/LVGL_UI_Creator/3rdParty/LVGL/lvgl" ABSOLUTE)
file(GLOB_RECURSE lvgl_sources "${lvgl_source}/src/*.c" "${lvgl_source}/src/*.cpp")
idf_component_register(SRCS ${lvgl_sources}
    INCLUDE_DIRS "${lvgl_source}" "${lvgl_source}/include" "${lvgl_source}/src"
    PRIV_REQUIRES esp_timer log)
target_compile_definitions(${COMPONENT_LIB} PUBLIC LV_CONF_SKIP=1)

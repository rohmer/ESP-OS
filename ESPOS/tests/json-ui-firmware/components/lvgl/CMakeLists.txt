# Test-only wrapper: the source bundle omits upstream examples/demos, while the
# upstream IDF wrapper unconditionally adds those directories as include paths.
get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(LVGL_ROOT "${ESPOS_ROOT}/tools/LVGL_UI_Creator/3rdParty/LVGL/lvgl")
file(GLOB_RECURSE lvgl_sources "${LVGL_ROOT}/src/*.c" "${LVGL_ROOT}/src/*.cpp")
idf_component_register(SRCS ${lvgl_sources}
    INCLUDE_DIRS "${LVGL_ROOT}" "${LVGL_ROOT}/src" "${LVGL_ROOT}/.."
    PRIV_REQUIRES esp_timer log)
target_compile_definitions(${COMPONENT_LIB} PUBLIC LV_CONF_SKIP=1)

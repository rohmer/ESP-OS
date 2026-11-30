cmake_minimum_required(VERSION 3.24)
project(ESPOSLvglMemory LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Existing LVGL 9.6 source")
# Build the actual allocator/widgets with the device's small TLSF configuration.
# Reusing Creator's 16 MiB arena would mask TLSF's per-pool size limit.
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(LV_FETCH_DEPENDENCIES OFF CACHE BOOL "" FORCE)
add_subdirectory("${creator}/3rdParty/LVGL/lvgl" lvgl)
if(MSVC)
    # The exact device configuration retains this deprecated zero-valued option;
    # LVGL emits a C23 #warning for it. Do not modify the vendored source.
    set_source_files_properties("${creator}/3rdParty/LVGL/lvgl/src/stdlib/builtin/lv_tlsf.c"
        TARGET_DIRECTORY lvgl
        PROPERTIES COMPILE_OPTIONS /std:clatest)
endif()
add_subdirectory("${espos}/components/grasp" grasp)
add_executable(lvgl_memory_tests Main.cpp)
target_compile_features(lvgl_memory_tests PRIVATE cxx_std_20)
target_include_directories(lvgl_memory_tests PRIVATE
    "${espos}/Keyboard/include")
if(MSVC)
    target_compile_options(lvgl_memory_tests PRIVATE /W4 /WX /utf-8 /EHsc /UNDEBUG)
else()
    target_compile_options(lvgl_memory_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
target_link_libraries(lvgl_memory_tests PRIVATE grasp::grasp lvgl::lvgl)
add_test(NAME LvglMemory_ActualTLSF_PoolLifetime COMMAND lvgl_memory_tests)
set_tests_properties(LvglMemory_ActualTLSF_PoolLifetime PROPERTIES TIMEOUT 30)

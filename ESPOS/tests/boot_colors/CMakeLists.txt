cmake_minimum_required(VERSION 3.24)
project(ESPOSBootColorRender LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Existing LVGL 9.6 source")
set(creator_build "${espos}/build/ui-creator-github" CACHE PATH "Existing desktop Creator build")
if(NOT MSVC OR NOT EXISTS "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib")
    message(FATAL_ERROR "Build ESPOSBundle/Build.ps1 first; this test reuses the existing MSVC desktop LVGL library without rebuilding it")
endif()
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(theme "${CMAKE_CURRENT_BINARY_DIR}/generated/espos_boot_screen.h")
add_custom_command(OUTPUT "${theme}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/GenerateTheme.py" "${CMAKE_CURRENT_LIST_DIR}/theme.yaml" "${theme}"
    DEPENDS GenerateTheme.py theme.yaml "${espos}/tools/python/espos_config.py"
    VERBATIM)
add_executable(boot_color_render Main.cpp "${theme}")
target_compile_features(boot_color_render PRIVATE cxx_std_20)
target_include_directories(boot_color_render PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${creator}/3rdParty/LVGL/lvgl" "${creator}/3rdParty/LVGL/lvgl/include"
    "${creator}/3rdParty/LVGL" "${creator}/3rdParty/SDL3/include"
    "${espos}/tests/startup/ui/fakes" "${espos}/Keyboard/include")
target_compile_definitions(boot_color_render PRIVATE
    LV_CONF_PATH="${creator}/3rdParty/LVGL/lv_conf_v9.h" LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE)
target_compile_options(boot_color_render PRIVATE /W4 /WX /utf-8 /EHsc /UNDEBUG)
target_link_libraries(boot_color_render PRIVATE
    "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib"
    "${creator_build}/native/3rdParty/SDL3/SDL3.lib"
    "${creator_build}/native/3rdParty/freetype-2.15.0/freetype.lib")
add_custom_command(TARGET boot_color_render POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${creator_build}/bin/SDL3.dll" "$<TARGET_FILE_DIR:boot_color_render>/SDL3.dll")
add_test(NAME BootColors_ActualLVGL_RGB565 COMMAND boot_color_render)
set_tests_properties(BootColors_ActualLVGL_RGB565 PROPERTIES TIMEOUT 30
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")

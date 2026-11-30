cmake_minimum_required(VERSION 3.24)
project(ESPOSWifiScreen LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Clean GitHub Creator checkout with LVGL 9.6")
set(creator_build "${espos}/build/ui-creator-github" CACHE PATH "Existing desktop Creator build")
if(NOT MSVC OR NOT EXISTS "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib")
    message(FATAL_ERROR "This native preview uses the existing MSVC desktop Creator LVGL/keyboard build. Build ESPOSBundle/Build.ps1 first.")
endif()
add_executable(wifi_setup_screen_tests Main.cpp "${espos}/Keyboard/WifiSetupEsp.cpp")
target_compile_features(wifi_setup_screen_tests PRIVATE cxx_std_20)
target_include_directories(wifi_setup_screen_tests PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../fakes" "${espos}/Keyboard/include"
    "${creator}/3rdParty/LVGL/lvgl" "${creator}/3rdParty/LVGL/lvgl/include"
    "${creator}/3rdParty/LVGL" "${creator}/3rdParty/AdvancedKeyboard/include"
    "${creator}/3rdParty/SDL3/include")
# Put real LVGL before the small startup-controller fakes.
target_include_directories(wifi_setup_screen_tests BEFORE PRIVATE
    "${creator}/3rdParty/LVGL/lvgl" "${creator}/3rdParty/LVGL/lvgl/include")
target_compile_definitions(wifi_setup_screen_tests PRIVATE
    LV_CONF_PATH="${creator}/3rdParty/LVGL/lv_conf_v9.h" LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE)
target_compile_options(wifi_setup_screen_tests PRIVATE /W4 /WX /utf-8 /EHsc)
target_link_libraries(wifi_setup_screen_tests PRIVATE
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib"
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard_prediction.lib"
    "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib"
    "${creator_build}/native/3rdParty/SDL3/SDL3.lib"
    "${creator_build}/native/3rdParty/freetype-2.15.0/freetype.lib")
add_custom_command(TARGET wifi_setup_screen_tests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${creator_build}/bin/SDL3.dll" "$<TARGET_FILE_DIR:wifi_setup_screen_tests>/SDL3.dll")
add_test(NAME WifiSetup_ActualLVGL COMMAND wifi_setup_screen_tests)
add_test(NAME WifiSetup_ActualLVGL_Portrait COMMAND wifi_setup_screen_tests --portrait)
add_test(NAME WifiSetup_ActualLVGL_1024x600 COMMAND wifi_setup_screen_tests --wide)
add_test(NAME WifiSetup_ActualLVGL_600x1024 COMMAND wifi_setup_screen_tests --portrait-wide)
set_tests_properties(WifiSetup_ActualLVGL WifiSetup_ActualLVGL_Portrait WifiSetup_ActualLVGL_1024x600 WifiSetup_ActualLVGL_600x1024 PROPERTIES TIMEOUT 30
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")

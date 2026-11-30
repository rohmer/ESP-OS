cmake_minimum_required(VERSION 3.24)
project(ESPOSManagedKeyboardCViewport LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Pinned Creator source")
set(creator_build "${espos}/build/ui-creator-github" CACHE PATH "Existing real native LVGL/keyboard build")
set(generated_ui "" CACHE PATH "Compiled-C export of the unchanged authored 1024x600 keyboard fixture")
foreach(required ui.c ui_assets.c ui.h project.json espos_managed_keyboard.c espos_managed_keyboard_viewport.h)
    if(NOT EXISTS "${generated_ui}/${required}")
        message(FATAL_ERROR "Pass -Dgenerated_ui=<ESP-OS compiled-C export>; missing ${required}")
    endif()
endforeach()
if(NOT MSVC OR NOT EXISTS "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib")
    message(FATAL_ERROR "Build the native Creator first; this test links its real LVGL/keyboard libraries")
endif()
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(input_compat "${espos}/tools/LVGL_UI_Creator/Runtime/compat/ScalingInputCompat.py")
set(textarea_source "${creator}/3rdParty/LVGL/lvgl/src/widgets/textarea/lv_textarea.c")
set(keyboard_source "${creator}/3rdParty/AdvancedKeyboard/src/Keyboard.cpp")
set(patched "${CMAKE_CURRENT_BINARY_DIR}/scaling-input-compat")
add_custom_command(OUTPUT "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp" "${patched}/manifest.json"
    COMMAND "${Python3_EXECUTABLE}" "${input_compat}" --lvgl-textarea "${textarea_source}"
        --advanced-keyboard "${keyboard_source}" --output-dir "${patched}"
    DEPENDS "${input_compat}" "${textarea_source}" "${keyboard_source}" VERBATIM)
add_executable(managed_keyboard_c_viewport Main.cpp "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp"
    "${generated_ui}/ui.c" "${generated_ui}/ui_assets.c" "${generated_ui}/espos_managed_keyboard.c")
# Match the ESP-OS component's actual wrapper linkage, rather than rewriting
# generated sources or calling the fitting helper directly from the test.
set_property(SOURCE "${generated_ui}/ui.c" APPEND PROPERTY COMPILE_DEFINITIONS
    ui_init=espos_generated_ui_init ui_deinit=espos_generated_ui_deinit)
target_compile_features(managed_keyboard_c_viewport PRIVATE c_std_11 cxx_std_20)
target_include_directories(managed_keyboard_c_viewport PRIVATE "${generated_ui}"
    "${creator}/3rdParty/LVGL/lvgl" "${creator}/3rdParty/LVGL/lvgl/include"
    "${creator}/3rdParty/LVGL" "${creator}/3rdParty/AdvancedKeyboard/include"
    "${creator}/3rdParty/LVGL/lvgl/src/widgets/textarea" "${creator}/3rdParty/AdvancedKeyboard/src"
    "${creator}/3rdParty/SDL3/include")
target_compile_definitions(managed_keyboard_c_viewport PRIVATE
    LV_CONF_PATH="${creator}/3rdParty/LVGL/lv_conf_v9.h" LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE
    UI_USE_STATIC_TEXT=1 GENERATED_UI_FIXTURE="${generated_ui}")
target_compile_options(managed_keyboard_c_viewport PRIVATE /W4 /utf-8 /UNDEBUG)
target_link_libraries(managed_keyboard_c_viewport PRIVATE
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib"
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard_prediction.lib"
    "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib"
    "${creator_build}/native/3rdParty/SDL3/SDL3.lib"
    "${creator_build}/native/3rdParty/freetype-2.15.0/freetype.lib")
add_custom_command(TARGET managed_keyboard_c_viewport POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${creator_build}/bin/SDL3.dll" "$<TARGET_FILE_DIR:managed_keyboard_c_viewport>/SDL3.dll")
foreach(size IN ITEMS 800x480 1024x600 480x800)
    add_test(NAME ManagedKeyboardC_ActualProject_${size} COMMAND managed_keyboard_c_viewport "${size}")
    set_tests_properties(ManagedKeyboardC_ActualProject_${size} PROPERTIES TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
endforeach()

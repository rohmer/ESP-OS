cmake_minimum_required(VERSION 3.24)
project(ESPOSManagedKeyboardViewport LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(adapter "${espos}/tools/LVGL_UI_Creator" CACHE PATH "Maintained ESP-OS deployment runtime")
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Pinned Creator source")
set(creator_build "${espos}/build/ui-creator-github" CACHE PATH "Existing native Creator build")
set(project_pb "${espos}/../my_espos/components/GeneratedUI/project.pb" CACHE FILEPATH "Unchanged authored project fixture")
if(NOT MSVC OR NOT EXISTS "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib")
    message(FATAL_ERROR "Build the native Creator first; this fixture reuses its real LVGL/keyboard/codec libraries")
endif()
if(NOT EXISTS "${project_pb}")
    message(FATAL_ERROR "Select the unchanged authored 1024x600 project fixture using -Dproject_pb=path/to/project.pb")
endif()
file(GLOB serialization_sources "${adapter}/LVSerial/Serialization/*.cpp")
list(FILTER serialization_sources EXCLUDE REGEX "/(Xml|PNGToArray|lodepng)\\.cpp$")
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(input_compat "${adapter}/Runtime/compat/ScalingInputCompat.py")
set(textarea_source "${creator}/3rdParty/LVGL/lvgl/src/widgets/textarea/lv_textarea.c")
set(keyboard_source "${creator}/3rdParty/AdvancedKeyboard/src/Keyboard.cpp")
set(patched "${CMAKE_CURRENT_BINARY_DIR}/scaling-input-compat")
add_custom_command(OUTPUT "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp" "${patched}/manifest.json"
    COMMAND "${Python3_EXECUTABLE}" "${input_compat}"
        --lvgl-textarea "${textarea_source}" --advanced-keyboard "${keyboard_source}" --output-dir "${patched}"
    DEPENDS "${input_compat}" "${textarea_source}" "${keyboard_source}" VERBATIM)
add_executable(managed_keyboard_viewport Main.cpp ${serialization_sources}
    "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp"
    "${adapter}/Runtime/common/Runtime.cpp" "${adapter}/Runtime/common/Validation.cpp")
target_compile_features(managed_keyboard_viewport PRIVATE cxx_std_20)
target_include_directories(managed_keyboard_viewport PRIVATE
    "${adapter}/Runtime/include" "${adapter}/Runtime/compat" "${adapter}/LVSerial"
    "${creator}/3rdParty/LVGL/lvgl" "${creator}/3rdParty/LVGL/lvgl/include"
    "${creator}/3rdParty/LVGL" "${creator}/3rdParty/AdvancedKeyboard/include"
    "${creator}/3rdParty/nanopb"
    "${creator}/3rdParty/LVGL/lvgl/src/widgets/textarea" "${creator}/3rdParty/AdvancedKeyboard/src"
    "${creator}/3rdParty/SDL3/include")
target_compile_definitions(managed_keyboard_viewport PRIVATE
    LV_CONF_PATH="${creator}/3rdParty/LVGL/lv_conf_v9.h" LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE
    LVSERIAL_USE_ADVANCED_KEYBOARD=1 LVSERIAL_USE_ADVANCED_KEYBOARD_PREDICTION=1
    LVSERIAL_USE_ADVANCED_KEYBOARD_BUILTIN_TRIE=1 LVSERIAL_USE_XML=0
    LVSERIAL_MINIMAL_RUNTIME=1 LVSERIAL_EMBEDDED_RUNTIME=1
    LVSERIAL_USE_TEXTBOX=1 LVSERIAL_USE_LAYERVIEW=1 LVSERIAL_USE_WINDOW=1
    LVGL_RUNTIME_VERSION="9.6" LVGL_RUNTIME_MAJOR=9 LVGL_RUNTIME_MINOR=6)
target_compile_options(managed_keyboard_viewport PRIVATE /W4 /utf-8 /EHsc /UNDEBUG)
target_link_libraries(managed_keyboard_viewport PRIVATE
    "${creator_build}/native/LVSerial/Device/LVSerialDevice.lib"
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib"
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard_prediction.lib"
    "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib"
    "${creator_build}/native/3rdParty/SDL3/SDL3.lib"
    "${creator_build}/native/3rdParty/freetype-2.15.0/freetype.lib")
add_custom_command(TARGET managed_keyboard_viewport POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${creator_build}/bin/SDL3.dll" "$<TARGET_FILE_DIR:managed_keyboard_viewport>/SDL3.dll")
foreach(size IN ITEMS 800x480 1024x600 480x800)
    add_test(NAME ManagedKeyboard_ActualProject_${size} COMMAND managed_keyboard_viewport "${project_pb}" "${size}")
    set_tests_properties(ManagedKeyboard_ActualProject_${size} PROPERTIES TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
endforeach()

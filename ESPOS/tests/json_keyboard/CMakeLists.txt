cmake_minimum_required(VERSION 3.22)
project(ESPOSKeyboardJsonContracts LANGUAGES CXX)
enable_testing()

get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(grasp "${ESPOS_ROOT}/components/grasp")
set(creator "${ESPOS_ROOT}/tools/LVGL_UI_Creator")
set(layouts "${ESPOS_ROOT}/third_party/AdvancedKeyboard/tools/layout")

# Exercise the real ESP32 allocator backend with the existing deterministic
# heap-capability fake. No board, SDK installation or dependency download is needed.
add_library(grasp_keyboard_fake STATIC
    "${grasp}/src/grasp/Allocation.cpp"
    "${grasp}/src/grasp/Diagnostics.cpp"
    "${grasp}/src/grasp/internal/PlatformEsp32.cpp")
target_include_directories(grasp_keyboard_fake PUBLIC
    "${grasp}/include" "${grasp}/third_party/nlohmann/include"
    "${grasp}/tests/native/fakes"
    PRIVATE "${grasp}/include/grasp" "${grasp}/include/grasp/internal")
target_compile_definitions(grasp_keyboard_fake PUBLIC ESP_PLATFORM=1
    GRASP_ENABLE_ADVANCED_DIAGNOSTICS=0)
target_compile_features(grasp_keyboard_fake PUBLIC cxx_std_20)

foreach(mode IN ITEMS device desktop)
    add_executable(keyboard_json_${mode} Main.cpp)
    target_compile_features(keyboard_json_${mode} PRIVATE cxx_std_20)
    target_include_directories(keyboard_json_${mode} PRIVATE "${creator}/LVSerial")
    if(mode STREQUAL "device")
        target_link_libraries(keyboard_json_${mode} PRIVATE grasp_keyboard_fake)
    endif()
    if(MSVC)
        target_compile_options(keyboard_json_${mode} PRIVATE /W4 /utf-8 /EHsc /UNDEBUG)
    else()
        target_compile_options(keyboard_json_${mode} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
endforeach()
if(MSVC)
    target_compile_options(grasp_keyboard_fake PRIVATE /W4 /utf-8 /EHsc)
else()
    target_compile_options(grasp_keyboard_fake PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME KeyboardJsonPSRAM COMMAND keyboard_json_device "${layouts}" psram)
add_test(NAME KeyboardJsonNoPSRAM COMMAND keyboard_json_device "${layouts}" absent)
add_test(NAME KeyboardJsonPSRAMExhausted COMMAND keyboard_json_device "${layouts}" exhausted)
add_test(NAME KeyboardJsonDesktop COMMAND keyboard_json_desktop "${layouts}" desktop)
set_tests_properties(KeyboardJsonPSRAM KeyboardJsonNoPSRAM KeyboardJsonPSRAMExhausted
    KeyboardJsonDesktop PROPERTIES TIMEOUT 30)

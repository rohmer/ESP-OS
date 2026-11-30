cmake_minimum_required(VERSION 3.24)
project(ESPOSUiScaleProof LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(creator "${espos}/third_party/LVGL_UI_Creator" CACHE PATH "Pinned Creator source")
set(creator_build "${espos}/build/ui-creator-github" CACHE PATH "Existing native Creator build")
configure_file(lv_conf.h.in "${CMAKE_CURRENT_BINARY_DIR}/lv_conf.h" @ONLY)
add_subdirectory("${espos}/components/grasp" grasp)
set(lvgl "${creator}/3rdParty/LVGL/lvgl")
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(input_compat "${espos}/tools/LVGL_UI_Creator/Runtime/compat/ScalingInputCompat.py")
set(textarea_source "${lvgl}/src/widgets/textarea/lv_textarea.c")
set(keyboard_source "${creator}/3rdParty/AdvancedKeyboard/src/Keyboard.cpp")
set(patched "${CMAKE_CURRENT_BINARY_DIR}/scaling-input-compat")
set(extra_outputs)
set(extra_inputs)
set(extra_arguments)
foreach(widget IN ITEMS arc buttonmatrix chart table dropdown)
    list(APPEND extra_outputs "${patched}/lv_${widget}.c")
    list(APPEND extra_inputs "${lvgl}/src/widgets/${widget}/lv_${widget}.c")
    list(APPEND extra_arguments "--lvgl-${widget}" "${lvgl}/src/widgets/${widget}/lv_${widget}.c")
endforeach()
add_custom_command(OUTPUT "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp" "${patched}/manifest.json" ${extra_outputs}
    COMMAND "${Python3_EXECUTABLE}" "${input_compat}"
        --lvgl-textarea "${textarea_source}" --advanced-keyboard "${keyboard_source}" --output-dir "${patched}" ${extra_arguments}
    DEPENDS "${input_compat}" "${textarea_source}" "${keyboard_source}" ${extra_inputs}
    VERBATIM)
add_executable(ui_scaling_proof Main.cpp
    "${patched}/lv_textarea.c" "${patched}/Keyboard.cpp" ${extra_outputs}
    "${lvgl}/src/stdlib/builtin/lv_mem_core_builtin.c"
    "${lvgl}/src/stdlib/builtin/lv_tlsf.c")
target_compile_features(ui_scaling_proof PRIVATE cxx_std_20)
target_include_directories(ui_scaling_proof PRIVATE
    "${espos}/Keyboard/include" "${espos}/tools/LVGL_UI_Creator/Runtime/common"
    "${lvgl}" "${lvgl}/include" "${creator}/3rdParty/LVGL"
    "${lvgl}/src/widgets/textarea" "${creator}/3rdParty/AdvancedKeyboard/src"
    "${lvgl}/src/widgets/arc" "${lvgl}/src/widgets/buttonmatrix" "${lvgl}/src/widgets/chart"
    "${lvgl}/src/widgets/table" "${lvgl}/src/widgets/dropdown"
    "${creator}/3rdParty/AdvancedKeyboard/include" "${creator}/3rdParty/SDL3/include")
target_compile_definitions(ui_scaling_proof PRIVATE LV_CONF_PATH="${CMAKE_CURRENT_BINARY_DIR}/lv_conf.h"
    LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE)
if(MSVC)
    target_compile_options(ui_scaling_proof PRIVATE /W4 /utf-8 /EHsc /UNDEBUG)
    set_source_files_properties("${lvgl}/src/stdlib/builtin/lv_tlsf.c" PROPERTIES COMPILE_OPTIONS /std:clatest)
endif()
target_link_libraries(ui_scaling_proof PRIVATE grasp::grasp
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard.lib"
    "${creator_build}/native/LVSerial/advanced-keyboard/advanced_keyboard_prediction.lib"
    "${creator_build}/native/3rdParty/LVGL/lvgl/lvgl.lib"
    "${creator_build}/native/3rdParty/SDL3/SDL3.lib"
    "${creator_build}/native/3rdParty/freetype-2.15.0/freetype.lib")
add_custom_command(TARGET ui_scaling_proof POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${creator_build}/bin/SDL3.dll" "$<TARGET_FILE_DIR:ui_scaling_proof>/SDL3.dll")
add_test(NAME UiScaling_RealLVGL_64KiB_TLSF COMMAND ui_scaling_proof)
add_test(NAME UiScaling_RealLVGL_Portrait_64KiB_TLSF COMMAND ui_scaling_proof --portrait)
set_tests_properties(UiScaling_RealLVGL_64KiB_TLSF UiScaling_RealLVGL_Portrait_64KiB_TLSF PROPERTIES TIMEOUT 30
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")

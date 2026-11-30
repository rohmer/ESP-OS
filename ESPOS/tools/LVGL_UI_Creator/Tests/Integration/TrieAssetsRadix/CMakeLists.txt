cmake_minimum_required(VERSION 3.24)
project(UICreatorRadixAssets LANGUAGES C CXX)
enable_testing()
get_filename_component(CREATOR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
get_filename_component(FIRMWARE "${CREATOR}/../.." ABSOLUTE)
set(CREATOR_RUNTIME_BUILD "${FIRMWARE}/build/ui-creator" CACHE PATH
    "Matching Release Creator build providing LVSerial/LVGLRuntime/LVGL/SDL3 archives")
set(ADVANCED_KEYBOARD_ROOT "${FIRMWARE}/third_party/AdvancedKeyboard" CACHE PATH
    "Pinned shared keyboard with NGTR v4 support")
if(NOT WIN32)
    message(FATAL_ERROR "This deployment-compatibility fixture currently uses the matching Windows Creator archives")
endif()
# Match the deployed firmware combination: the exported serializer/UI runtime
# and the independently maintained pinned prediction engine. The direct engine
# objects resolve the C facade before the legacy archive's v3-only copies.
add_executable(UICreatorRadixAssetTests ../TrieAssetsRadix.cpp
    "${CREATOR}/LVSerial/Serialization/ProjectTries.cpp"
    "${ADVANCED_KEYBOARD_ROOT}/src/Prediction.cpp"
    "${ADVANCED_KEYBOARD_ROOT}/src/PredictionModel.cpp"
    "${ADVANCED_KEYBOARD_ROOT}/src/PredictionPrefix.cpp"
    "${ADVANCED_KEYBOARD_ROOT}/src/PredictionStorage.cpp"
    "${ADVANCED_KEYBOARD_ROOT}/src/Utf8Fold.cpp")
target_compile_features(UICreatorRadixAssetTests PRIVATE cxx_std_20)
target_include_directories(UICreatorRadixAssetTests PRIVATE
    "${ADVANCED_KEYBOARD_ROOT}/include" "${ADVANCED_KEYBOARD_ROOT}/src"
    "${CREATOR}/LVSerial" "${CREATOR}/LVSerial/Device" "${CREATOR}/3rdParty/nanopb"
    "${CREATOR}/3rdParty/LVGL" "${CREATOR}/3rdParty/LVGL/lvgl/include"
    "${CREATOR}/3rdParty/LVGL/lvgl/include/lvgl"
    "${CREATOR_RUNTIME_BUILD}/3rdParty/SDL3/include-revision"
    "${CREATOR}/3rdParty/SDL3/include")
target_compile_definitions(UICreatorRadixAssetTests PRIVATE
    LV_CONF_PATH="${CREATOR}/3rdParty/LVGL/lv_conf_v9.h"
    LV_KCONFIG_IGNORE LV_LVGL_H_INCLUDE_SIMPLE
    LVSERIAL_USE_ADVANCED_KEYBOARD=1 LVSERIAL_USE_ADVANCED_KEYBOARD_PREDICTION=1
    LVSERIAL_USE_ADVANCED_KEYBOARD_BUILTIN_TRIE=1 ADVKBD_HAS_BUNDLED_MODELS=0)
target_link_libraries(UICreatorRadixAssetTests PRIVATE
    "${CREATOR_RUNTIME_BUILD}/LVSerial/LVSerial.lib"
    "${CREATOR_RUNTIME_BUILD}/Runtime/LVGLRuntime_9_6.lib"
    "${CREATOR_RUNTIME_BUILD}/LVSerial/Device/LVSerialDevice.lib"
    "${CREATOR_RUNTIME_BUILD}/3rdParty/LVGL/lvgl/lvgl.lib"
    "${CREATOR_RUNTIME_BUILD}/3rdParty/SDL3/SDL3.lib"
    user32 gdi32 winspool shell32 ole32 oleaut32 uuid comdlg32 advapi32)
if(MSVC)
    target_compile_options(UICreatorRadixAssetTests PRIVATE /utf-8 /W4 /EHsc /UNDEBUG)
endif()
add_custom_command(TARGET UICreatorRadixAssetTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CREATOR_RUNTIME_BUILD}/bin/SDL3.dll" "$<TARGET_FILE_DIR:UICreatorRadixAssetTests>"
    VERBATIM)
add_test(NAME UICreatorRadixAssets COMMAND UICreatorRadixAssetTests)
set_tests_properties(UICreatorRadixAssets PROPERTIES TIMEOUT 60)

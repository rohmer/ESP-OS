get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(UI_CREATOR_ROOT "${ESPOS_ROOT}/tools/LVGL_UI_Creator")
file(GLOB json_ui_serializers "${UI_CREATOR_ROOT}/LVSerial/Serialization/*.cpp")
list(FILTER json_ui_serializers EXCLUDE REGEX "/(PNGToArray|lodepng)\\.cpp$")
file(GLOB json_ui_runtime "${UI_CREATOR_ROOT}/Runtime/common/*.cpp")
idf_component_register(SRCS "main.cpp" ${json_ui_serializers} ${json_ui_runtime}
    "${UI_CREATOR_ROOT}/LVSerial/Device/lvserial_pb.c"
    "${UI_CREATOR_ROOT}/LVSerial/Device/lvserial_defaults.c"
    "${UI_CREATOR_ROOT}/LVSerial/Proto/lvserial.pb.c"
    "${UI_CREATOR_ROOT}/3rdParty/nanopb/pb_common.c"
    "${UI_CREATOR_ROOT}/3rdParty/nanopb/pb_decode.c"
    "${UI_CREATOR_ROOT}/3rdParty/nanopb/pb_encode.c"
    INCLUDE_DIRS "." "${UI_CREATOR_ROOT}/Runtime/include"
        "${UI_CREATOR_ROOT}/Runtime/compat" "${UI_CREATOR_ROOT}/LVSerial"
        "${UI_CREATOR_ROOT}/LVSerial/Device" "${UI_CREATOR_ROOT}/LVSerial/Proto"
        "${UI_CREATOR_ROOT}/3rdParty/nanopb"
    REQUIRES grasp lvgl AdvancedKeyboard esp_timer)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
set_target_properties(${COMPONENT_LIB} PROPERTIES C_STANDARD 99 CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    LVSERIAL_MINIMAL_RUNTIME=1 LVSERIAL_EMBEDDED_RUNTIME=1 LVSERIAL_USE_XML=1
    LVSERIAL_USE_TEXTBOX=1 LVSERIAL_USE_LAYERVIEW=1 LVSERIAL_USE_WINDOW=1
    LVSERIAL_USE_ADVANCED_KEYBOARD=1 LVSERIAL_ENABLE_LEGACY_IMAGE_DECODERS=1
    LVGL_RUNTIME_VERSION="9.6" LVGL_RUNTIME_MAJOR=9 LVGL_RUNTIME_MINOR=6)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-frtti> $<$<COMPILE_LANGUAGE:CXX>:-std=c++20>)
foreach(json_ui_reference IN ITEMS compact.pb legacy.pb xml json)
    string(REPLACE "." "_" json_ui_symbol "${json_ui_reference}")
    target_add_binary_data(${COMPONENT_LIB}
        "${CMAKE_CURRENT_LIST_DIR}/../fixtures/reference.${json_ui_reference}" BINARY
        RENAME_TO "json_ui_reference_${json_ui_symbol}")
endforeach()
if(JSON_UI_COMPAT_PROJECT)
    target_add_binary_data(${COMPONENT_LIB} "${JSON_UI_COMPAT_PROJECT}" BINARY
        RENAME_TO json_ui_existing_project)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE JSON_UI_HAS_EXISTING_PROJECT=1)
endif()

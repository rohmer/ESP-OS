set(adapter_root "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(bundle_root "${adapter_root}/.." ABSOLUTE)
get_filename_component(deployment_root "${bundle_root}/.." ABSOLUTE)
get_filename_component(firmware_root "${deployment_root}/../.." ABSOLUTE)
set(generated "${PROJECT_BINARY_DIR}/espos-adapter")
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
foreach(required UICreator UICreatorCodeGeneration)
    if(NOT TARGET ${required})
        message(FATAL_ERROR "The GitHub editor no longer provides ${required}; review the ESPOS adapter before publishing a new runtime.")
    endif()
endforeach()
execute_process(COMMAND "${Python3_EXECUTABLE}" "${adapter_root}/Prepare.py"
    --source "${PROJECT_SOURCE_DIR}" --output "${generated}"
    COMMAND_ERROR_IS_FATAL ANY)

get_target_property(editor_sources UICreator SOURCES)
foreach(relative main.cpp Windows/UI.cpp Windows/Menus.cpp)
    set(original "${PROJECT_SOURCE_DIR}/UICreator/${relative}")
    get_filename_component(overlay_name "${relative}" NAME)
    set(overlay "${generated}/${overlay_name}")
    if(NOT original IN_LIST editor_sources)
        message(FATAL_ERROR "The upstream editor source list changed: ${original}")
    endif()
    list(REMOVE_ITEM editor_sources "${original}")
    list(APPEND editor_sources "${overlay}")
    get_filename_component(original_directory "${original}" DIRECTORY)
    set_source_files_properties("${overlay}" TARGET_DIRECTORY UICreator
        PROPERTIES INCLUDE_DIRECTORIES "${original_directory}")
endforeach()
set_property(TARGET UICreator PROPERTY SOURCES "${editor_sources}")
target_sources(UICreator PRIVATE "${adapter_root}/ESPOSEditor.cpp")
target_include_directories(UICreator PRIVATE "${adapter_root}" "${generated}/CodeGeneration"
    "${PROJECT_SOURCE_DIR}/UICreator")

# Copy only ESPOS-owned deployment glue into the build tree. Its quoted includes
# resolve the current upstream code-generator headers, not historical headers.
foreach(name ESPOSExport.cpp ESPOSExport.h ESPOSProtobufResources.cpp ESPOSProtobufResources.h)
    configure_file("${deployment_root}/CodeGeneration/${name}" "${generated}/CodeGeneration/${name}" COPYONLY)
endforeach()
set(adapter_header "${generated}/CodeGeneration/ESPOSAdapterSource.h")
set(runtime_header "${generated}/CodeGeneration/ESPOSProtobufSource.h")
# The exported adapter must implement the same startup/readiness contract as
# this ESPOS firmware. Historical Creator templates predate the Aspect boot
# sequence; embedding them produces undefined begin_startup/boot-screen symbols.
set(startup "${firmware_root}/Keyboard/GeneratedUIStartup.cpp")
set(keyboard_cmake "${firmware_root}/Keyboard/CMakeLists.txt")
set(lvgl_kconfig "${PROJECT_SOURCE_DIR}/3rdParty/LVGL/lvgl")
file(GLOB_RECURSE lvgl_kconfig_inputs CONFIGURE_DEPENDS "${lvgl_kconfig}/Kconfig")
add_custom_command(OUTPUT "${adapter_header}"
    COMMAND "${Python3_EXECUTABLE}" "${deployment_root}/CodeGeneration/EmbedESPOSAdapter.py"
        "${startup}" "${keyboard_cmake}" "${lvgl_kconfig}" "${adapter_header}"
    DEPENDS "${deployment_root}/CodeGeneration/EmbedESPOSAdapter.py" "${startup}" "${keyboard_cmake}" ${lvgl_kconfig_inputs}
    VERBATIM)
file(GLOB_RECURSE runtime_inputs CONFIGURE_DEPENDS
    "${deployment_root}/Runtime/common/*" "${deployment_root}/Runtime/include/*"
    "${deployment_root}/Runtime/compat/*" "${deployment_root}/LVSerial/Serialization/*"
    "${deployment_root}/LVSerial/Device/*" "${deployment_root}/LVSerial/Proto/*"
    "${ADVKBD_SOURCE_ROOT}/include/*" "${ADVKBD_SOURCE_ROOT}/src/*.h")
add_custom_command(OUTPUT "${runtime_header}"
    COMMAND "${Python3_EXECUTABLE}" "${deployment_root}/CodeGeneration/EmbedESPOSProtobuf.py"
        "${PROJECT_SOURCE_DIR}" "${runtime_header}"
    DEPENDS "${deployment_root}/CodeGeneration/EmbedESPOSProtobuf.py" ${runtime_inputs}
    VERBATIM)
# The code-generator target belongs to an upstream subdirectory. An explicit
# resource target keeps these root-directory custom commands in its build graph.
add_custom_target(ESPOSUIResources DEPENDS "${adapter_header}" "${runtime_header}")
add_dependencies(UICreatorCodeGeneration ESPOSUIResources)
target_sources(UICreatorCodeGeneration PRIVATE "${generated}/CodeGeneration/ESPOSExport.cpp"
    "${generated}/CodeGeneration/ESPOSProtobufResources.cpp" "${adapter_header}" "${runtime_header}")
target_include_directories(UICreatorCodeGeneration BEFORE PRIVATE "${generated}/CodeGeneration")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${adapter_root}/Prepare.py"
    "${PROJECT_SOURCE_DIR}/UICreator/main.cpp"
    "${PROJECT_SOURCE_DIR}/UICreator/Windows/UI.cpp"
    "${PROJECT_SOURCE_DIR}/UICreator/Windows/Menus.cpp")

# Identify the ESPOS-owned adapter separately from the untouched GitHub source.
set(adapter_inputs "${adapter_root}/Prepare.py" "${adapter_root}/ESPOSEditor.cpp"
    "${adapter_root}/ESPOSEditor.h" "${adapter_root}/ProjectHook.cmake" "${adapter_root}/Integrate.cmake"
    "${deployment_root}/CodeGeneration/ESPOSExport.cpp" "${deployment_root}/CodeGeneration/ESPOSExport.h"
    "${deployment_root}/CodeGeneration/ESPOSProtobufResources.cpp" "${deployment_root}/CodeGeneration/ESPOSProtobufResources.h"
    "${deployment_root}/CodeGeneration/EmbedESPOSProtobuf.py" "${deployment_root}/CodeGeneration/EmbedESPOSAdapter.py"
    "${startup}" "${keyboard_cmake}" "${deployment_root}/ImgLib/stb_image.h"
    "${deployment_root}/CodeGeneration/Targets/Target.h" ${lvgl_kconfig_inputs} ${runtime_inputs})
list(REMOVE_DUPLICATES adapter_inputs)
list(SORT adapter_inputs)
set(adapter_description "{\n  \"format\": 1,\n  \"firmware_runtime\": \"ESP-OS Grasp-aware deployment adapter\",\n  \"files\": {")
set(separator "")
foreach(input IN LISTS adapter_inputs)
    if(EXISTS "${input}")
        file(RELATIVE_PATH relative "${deployment_root}" "${input}")
        file(TO_CMAKE_PATH "${relative}" relative)
        file(SHA256 "${input}" fingerprint)
        string(APPEND adapter_description "${separator}\n    \"${relative}\": \"${fingerprint}\"")
        set(separator ",")
    endif()
endforeach()
string(APPEND adapter_description "\n  }\n}\n")
file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
file(WRITE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/espos-adapter.json" "${adapter_description}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${adapter_inputs})

if(BUILD_TESTING AND NOT TARGET UICreatorESPOSExportTests)
    add_executable(UICreatorESPOSExportTests "${deployment_root}/Tests/Integration/CodeGeneration/ESPOSExport.cpp")
    target_link_libraries(UICreatorESPOSExportTests PRIVATE UICreatorCodeGeneration)
    target_include_directories(UICreatorESPOSExportTests PRIVATE "${generated}/CodeGeneration")
    target_compile_definitions(UICreatorESPOSExportTests PRIVATE UICREATOR_SOURCE_ROOT="${deployment_root}")
    if(MSVC)
        target_compile_options(UICreatorESPOSExportTests PRIVATE /utf-8)
    endif()
endif()

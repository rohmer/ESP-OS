find_package(Python3 COMPONENTS Interpreter REQUIRED)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    Targets/Compat9.h Targets/Compat8.h Targets/GenerateCompat.py)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Targets/GenerateCompat.py"
    --output "${CMAKE_CURRENT_BINARY_DIR}/include/Targets/CompatSource.h"
    COMMAND_ERROR_IS_FATAL ANY)
set(UICREATOR_MICROPYTHON_EXECUTABLE "" CACHE FILEPATH "MicroPython executable built with the official LVGL binding, for native export smoke tests")
set(UICREATOR_MICROPYTHON_WSL_DISTRIBUTION "" CACHE STRING "Optional WSL distribution used to run the LVGL-enabled MicroPython interpreter from Windows")
file(GLOB_RECURSE keyboard_resources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/LVSerial/Widgets/AdvancedKeyboard/*")
set(keyboard_source_header "${CMAKE_CURRENT_BINARY_DIR}/include/AdvancedKeyboardSource.h")
add_custom_command(OUTPUT "${keyboard_source_header}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedAdvancedKeyboard.py"
        "${PROJECT_SOURCE_DIR}/LVSerial/Widgets/AdvancedKeyboard" "${keyboard_source_header}"
    DEPENDS EmbedAdvancedKeyboard.py ${keyboard_resources} VERBATIM)
file(GLOB micropython_resources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/MicroPython/*.py")
set(micropython_source_header "${CMAKE_CURRENT_BINARY_DIR}/include/MicroPythonSource.h")
add_custom_command(OUTPUT "${micropython_source_header}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedMicroPython.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/MicroPython" "${micropython_source_header}"
    DEPENDS EmbedMicroPython.py ${micropython_resources} VERBATIM)
set(espos_adapter_source "${CMAKE_CURRENT_BINARY_DIR}/include/ESPOSAdapterSource.h")
set(espos_adapter_template "${PROJECT_SOURCE_DIR}/Integrations/ESPOS/templates/Keyboard/GeneratedUIStartup.cpp")
set(espos_adapter_cmake "${PROJECT_SOURCE_DIR}/Integrations/ESPOS/templates/Keyboard/CMakeLists.txt")
get_filename_component(espos_firmware_root "${PROJECT_SOURCE_DIR}/../.." ABSOLUTE)
if(EXISTS "${espos_firmware_root}/Keyboard/GeneratedUIStartup.cpp")
    set(espos_adapter_template "${espos_firmware_root}/Keyboard/GeneratedUIStartup.cpp")
    set(espos_adapter_cmake "${espos_firmware_root}/Keyboard/CMakeLists.txt")
endif()
set(espos_lvgl_kconfig "${PROJECT_SOURCE_DIR}/3rdParty/LVGL/lvgl/Kconfig")
add_custom_command(OUTPUT "${espos_adapter_source}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedESPOSAdapter.py"
        "${espos_adapter_template}" "${espos_adapter_cmake}" "${espos_lvgl_kconfig}" "${espos_adapter_source}"
    DEPENDS EmbedESPOSAdapter.py "${espos_adapter_template}" "${espos_adapter_cmake}" "${espos_lvgl_kconfig}" VERBATIM)
file(GLOB_RECURSE espos_protobuf_resources CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/Runtime/common/*" "${PROJECT_SOURCE_DIR}/Runtime/include/*"
    "${PROJECT_SOURCE_DIR}/Runtime/compat/*" "${PROJECT_SOURCE_DIR}/LVSerial/Serialization/*"
    "${PROJECT_SOURCE_DIR}/LVSerial/Device/*" "${PROJECT_SOURCE_DIR}/LVSerial/Proto/*"
    "${PROJECT_SOURCE_DIR}/3rdParty/nanopb/*")
set(espos_protobuf_source "${CMAKE_CURRENT_BINARY_DIR}/include/ESPOSProtobufSource.h")
add_custom_command(OUTPUT "${espos_protobuf_source}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedESPOSProtobuf.py"
        "${PROJECT_SOURCE_DIR}" "${espos_protobuf_source}"
    DEPENDS EmbedESPOSProtobuf.py ${espos_protobuf_resources}
        "${PROJECT_SOURCE_DIR}/ImgLib/stb_image.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/Targets/Target.h" ${keyboard_resources} "${PROJECT_SOURCE_DIR}/LICENSE"
    VERBATIM)
add_library(UICreatorCodeGeneration STATIC CodeGeneratorBase.cpp CCodeGenerator.cpp ESPOSExport.cpp ESPOSProtobufResources.cpp MicroPythonCodeGenerator.cpp XmlCodeGenerator.cpp FigmaImporter.cpp ProjectAssets.cpp Targets/Target.cpp Targets/Pixels.cpp "${keyboard_source_header}" "${micropython_source_header}" "${espos_adapter_source}" "${espos_protobuf_source}")
target_link_libraries(UICreatorCodeGeneration PUBLIC LVSerial)
target_include_directories(UICreatorCodeGeneration BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
target_include_directories(UICreatorCodeGeneration PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(UICreatorCodeGeneration PRIVATE /utf-8)
endif()
add_executable(UICreatorCodeGen Main.cpp)
target_link_libraries(UICreatorCodeGen PRIVATE UICreatorCodeGeneration)

add_executable(LVGLCompiler LVGLCompiler.cpp)
target_link_libraries(LVGLCompiler PRIVATE UICreatorCodeGeneration)
if(MSVC)
    target_compile_options(LVGLCompiler PRIVATE /utf-8)
endif()

if(BUILD_TESTING AND UICREATOR_USE_LVGL9)
    add_test(NAME UICreatorCompatEmbedding COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${PROJECT_SOURCE_DIR}/Tests/UnitTests/CodeGeneration" -p test_compat_embedding.py -v)
    add_executable(UICreatorESPOSExportTests "${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/ESPOSExport.cpp")
    target_link_libraries(UICreatorESPOSExportTests PRIVATE UICreatorCodeGeneration)
    target_compile_definitions(UICreatorESPOSExportTests PRIVATE UICREATOR_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
    if(MSVC)
        target_compile_options(UICreatorESPOSExportTests PRIVATE /utf-8)
    endif()
    add_test(NAME UICreatorESPOSExport COMMAND UICreatorESPOSExportTests)
    set_tests_properties(UICreatorESPOSExport PROPERTIES LABELS "functional;export;espos" TIMEOUT 60)
    add_test(NAME UICreatorMicroPythonRuntime
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tests/Integration/MicroPython/test_runtime.py")
    set_tests_properties(UICreatorMicroPythonRuntime PROPERTIES LABELS "functional;micropython" TIMEOUT 60)
    add_test(NAME UICreatorMicroPythonExport
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/MicroPythonExport/test_export.py"
            --compiler "$<TARGET_FILE:LVGLCompiler>" --codegen "$<TARGET_FILE:UICreatorCodeGen>"
            --source-root "${PROJECT_SOURCE_DIR}" --output "${CMAKE_CURRENT_BINARY_DIR}/micropython-test")
    set_tests_properties(UICreatorMicroPythonExport PROPERTIES LABELS "functional;export;micropython" TIMEOUT 120
        FIXTURES_SETUP MicroPythonExport)
    foreach(micropython_case RoundTrip Assets Paths Rejections)
        string(TOLOWER "${micropython_case}" micropython_case_argument)
        add_test(NAME UICreatorMicroPython${micropython_case}
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/MicroPythonExport/test_regressions.py"
                --case "${micropython_case_argument}" --compiler "$<TARGET_FILE:LVGLCompiler>" --codegen "$<TARGET_FILE:UICreatorCodeGen>"
                --source-root "${PROJECT_SOURCE_DIR}" --output "${CMAKE_CURRENT_BINARY_DIR}/micropython-regressions/${micropython_case_argument}")
        set_tests_properties(UICreatorMicroPython${micropython_case} PROPERTIES LABELS "functional;export;micropython" TIMEOUT 120)
    endforeach()
    if(WIN32)
        add_test(NAME UICreatorMicroPythonInstalledCLI COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
            -File "${PROJECT_SOURCE_DIR}/Tests/Integration/Packaging/InstalledMicroPython.ps1"
            -BinaryDirectory "$<TARGET_FILE_DIR:LVGLCompiler>"
            -OutputDirectory "${CMAKE_CURRENT_BINARY_DIR}/micropython-installed-cli")
        set_tests_properties(UICreatorMicroPythonInstalledCLI PROPERTIES LABELS "functional;packaging;micropython" TIMEOUT 60)
    endif()
    if(UICREATOR_MICROPYTHON_EXECUTABLE)
        set(micropython_native_arguments)
        if(UICREATOR_MICROPYTHON_WSL_DISTRIBUTION)
            list(APPEND micropython_native_arguments --wsl-distribution "${UICREATOR_MICROPYTHON_WSL_DISTRIBUTION}")
        endif()
        add_test(NAME UICreatorMicroPythonNative
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tests/Integration/MicroPython/run_native.py"
                --interpreter "${UICREATOR_MICROPYTHON_EXECUTABLE}"
                --export "${CMAKE_CURRENT_BINARY_DIR}/micropython-test/generated"
                --report "${CMAKE_CURRENT_BINARY_DIR}/micropython-test/native-verification.json" ${micropython_native_arguments})
        set_tests_properties(UICreatorMicroPythonNative PROPERTIES
            FIXTURES_REQUIRED MicroPythonExport LABELS "functional;micropython;native" TIMEOUT 120)
    endif()
    add_executable(UICreatorCodeGenFixture ../Tests/Integration/CodeGeneration/Fixture.cpp)
    target_link_libraries(UICreatorCodeGenFixture PRIVATE UICreatorCodeGeneration)
    set(generated_dir "${CMAKE_CURRENT_BINARY_DIR}/generated_test")
    add_custom_command(OUTPUT "${generated_dir}/ui.c" "${generated_dir}/ui_assets.c" "${generated_dir}/ui.h" "${generated_dir}/fixture_ids.h"
        COMMAND UICreatorCodeGenFixture "${generated_dir}" "${PROJECT_SOURCE_DIR}"
        DEPENDS UICreatorCodeGenFixture
        VERBATIM)
    add_executable(UICreatorGeneratedCTests ../Tests/Integration/CodeGeneration/Generated.c
        "${generated_dir}/ui.c" "${generated_dir}/ui_assets.c"
        ../LVSerial/Widgets/AdvancedKeyboard/TextareaInputMode.c)
    target_include_directories(UICreatorGeneratedCTests PRIVATE "${generated_dir}" "${PROJECT_SOURCE_DIR}/LVSerial/Widgets/AdvancedKeyboard/include")
    target_link_libraries(UICreatorGeneratedCTests PRIVATE lvgl::lvgl)
    if(MSVC)
        target_compile_options(UICreatorCodeGenFixture PRIVATE /utf-8)
        target_compile_options(UICreatorGeneratedCTests PRIVATE /utf-8)
    endif()
    set_target_properties(UICreatorGeneratedCTests PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    include("${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Versions/Register.cmake")
    include("${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Interactions/Register.cmake")
    include("${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/ScreenFocus/Register.cmake")
    include("${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Variables/Register.cmake")
    include("${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Memory/Register.cmake")
    add_test(NAME LVGLCompilerCLI COMMAND "${CMAKE_COMMAND}" "-DCOMPILER=$<TARGET_FILE:LVGLCompiler>" "-DGENERATED_DIR=${generated_dir}" -P "${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Compiler.cmake")
    add_test(NAME UICreatorGeneratedC COMMAND UICreatorGeneratedCTests)
    add_test(NAME UICreatorCodeGenJSON COMMAND UICreatorCodeGen "${generated_dir}/fixture.json" "${generated_dir}/from-json")
    add_test(NAME UICreatorCodeGenProtobuf COMMAND UICreatorCodeGen "${generated_dir}/fixture.pb" "${generated_dir}/from-protobuf")
    add_test(NAME UICreatorCodeGenDeterminism COMMAND "${CMAKE_COMMAND}" "-DGENERATED_DIR=${generated_dir}"
        -P "${PROJECT_SOURCE_DIR}/Tests/Integration/CodeGeneration/Compare.cmake")
    set_tests_properties(UICreatorCodeGenDeterminism PROPERTIES DEPENDS "UICreatorCodeGenJSON;UICreatorCodeGenProtobuf")
endif()

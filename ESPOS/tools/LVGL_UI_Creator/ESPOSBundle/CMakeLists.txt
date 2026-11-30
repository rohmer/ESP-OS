cmake_minimum_required(VERSION 3.24)
project(ESPOSUIDesigner LANGUAGES NONE)

include(ExternalProject)
include(CTest)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR "The ESPOS bundled runtime currently targets Windows x64. Build the upstream checkout directly on other hosts.")
endif()
if(NOT CMAKE_GENERATOR STREQUAL "Ninja")
    message(FATAL_ERROR "Configure the ESPOS UI Designer adapter with -G Ninja, or build UICreator.sln in Visual Studio, which runs Build.ps1 with the selected configuration.")
endif()

set(bundle_root "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(firmware_root "${bundle_root}/../../.." ABSOLUTE)
file(READ "${bundle_root}/upstream.json" upstream)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${bundle_root}/upstream.json")
string(JSON checkout_relative GET "${upstream}" checkout_directory)
set(upstream_root "${firmware_root}/${checkout_relative}")
set(native_build "${CMAKE_BINARY_DIR}/native")
set(ESPOS_UI_RUNTIME_DIRECTORY "${bundle_root}/runtime/windows-x64" CACHE PATH "Runtime launched by ESPOS Project Creator")
set(ESPOS_UI_BUILD_JOBS 4 CACHE STRING "Parallel UI Designer compilation jobs")
option(ESPOS_UI_OFFLINE "Build the existing verified GitHub checkout without fetching" OFF)
option(ESPOS_UI_STAGE_RUNTIME "Update Project Creator's bundled runtime after a successful build" ON)
option(ESPOS_UI_EXPORT_ADAPTER "Retain ESPOS project binding and C/Protobuf export in the GitHub editor" ON)
option(ESPOS_UI_DEPENDENCIES_ONLY "Build only native conversion/training libraries" OFF)
set(ESPOS_UI_ADDITIONAL_TARGETS "" CACHE STRING "Additional upstream targets to build")
set(ESPOS_UI_CRT_DIRECTORY "" CACHE PATH "Matching MSVC runtime DLL directory")
set(ESPOS_UI_PROJECT_TOOL_DIRECTORY "" CACHE PATH "Optional prepared upstream project-helper runtime")
set(IMAGEQUANT_CARGO "" CACHE FILEPATH "Cargo used by native image converters")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "UI Designer configuration" FORCE)
endif()
if(NOT ESPOS_UI_CRT_DIRECTORY)
    set(redist_roots "$ENV{VCToolsRedistDir}")
    find_program(espos_vswhere vswhere.exe PATHS
        "$ENV{ProgramFiles}/Microsoft Visual Studio/Installer"
        "$ENV{ProgramFiles\(x86\)}/Microsoft Visual Studio/Installer")
    if(espos_vswhere)
        execute_process(COMMAND "${espos_vswhere}" -latest -products *
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            OUTPUT_VARIABLE vs_root OUTPUT_STRIP_TRAILING_WHITESPACE)
        file(GLOB installed_redists LIST_DIRECTORIES TRUE "${vs_root}/VC/Redist/MSVC/*")
        list(SORT installed_redists COMPARE NATURAL ORDER DESCENDING)
        list(APPEND redist_roots ${installed_redists})
    endif()
    foreach(redist IN LISTS redist_roots)
        if(NOT redist)
            continue()
        endif()
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            file(GLOB candidates LIST_DIRECTORIES TRUE "${redist}/debug_nonredist/x64/Microsoft.VC*.DebugCRT")
        else()
            file(GLOB candidates LIST_DIRECTORIES TRUE "${redist}/x64/Microsoft.VC*.CRT")
        endif()
        if(candidates)
            list(GET candidates 0 selected_crt)
            set(ESPOS_UI_CRT_DIRECTORY "${selected_crt}" CACHE PATH "Matching MSVC runtime DLL directory" FORCE)
            break()
        endif()
    endforeach()
    if(NOT ESPOS_UI_CRT_DIRECTORY)
        message(FATAL_ERROR "Cannot locate the MSVC runtime DLLs. Use ESPOSBundle/Build.ps1 from an installed Visual Studio C++ environment, or set ESPOS_UI_CRT_DIRECTORY.")
    endif()
endif()
if(NOT ESPOS_UI_BUILD_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "ESPOS_UI_BUILD_JOBS must be a positive integer")
endif()
if(ESPOS_UI_OFFLINE)
    set(source_mode --offline)
    set(keyboard_mode --check)
else()
    set(source_mode --update)
    set(keyboard_mode --init)
endif()

# This runs on every build, including an otherwise up-to-date editor. Source.py
# rejects edited/divergent checkouts instead of resetting or stashing them.
add_custom_target(ESPOSUIDesignerSource
    COMMAND "${Python3_EXECUTABLE}" "${bundle_root}/Source.py"
        --firmware-root "${firmware_root}" ${source_mode}
    COMMAND "${Python3_EXECUTABLE}" "${upstream_root}/Integrations/AdvancedKeyboard/dependency.py"
        --project-root "${upstream_root}" --kind creator ${keyboard_mode}
    USES_TERMINAL VERBATIM)

set(configure_arguments
    -S "${upstream_root}" -B "${native_build}" -G Ninja
    "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
    "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${CMAKE_BINARY_DIR}/bin"
    "-DPython3_EXECUTABLE=${Python3_EXECUTABLE}"
    -DUICREATOR_WINDOWS_ARCH=x64 -DBUILD_TESTING=ON
    -DUICREATOR_TEST_LVGL_VERSIONS=OFF
    "-DUICREATOR_PREBUILT_PROJECT_TOOL_DIR=${ESPOS_UI_PROJECT_TOOL_DIRECTORY}")
if(IMAGEQUANT_CARGO)
    list(APPEND configure_arguments "-DIMAGEQUANT_CARGO=${IMAGEQUANT_CARGO}")
endif()
if(ESPOS_UI_EXPORT_ADAPTER)
    list(APPEND configure_arguments "-DCMAKE_PROJECT_LVGL_UI_Creator_INCLUDE=${bundle_root}/Adapter/ProjectHook.cmake")
else()
    # Clear an earlier enabled build's native cache hook and generated metadata.
    list(APPEND configure_arguments "-DCMAKE_PROJECT_LVGL_UI_Creator_INCLUDE=")
    file(REMOVE "${CMAKE_BINARY_DIR}/bin/espos-adapter.json")
endif()
set(editor_targets UICreator UICreatorCodeGen LVGLCompiler UICreatorConverter UICreatorModelGen UICreatorViewer)
if(ESPOS_UI_EXPORT_ADAPTER AND BUILD_TESTING)
    list(APPEND editor_targets UICreatorESPOSExportTests)
endif()
if(ESPOS_UI_DEPENDENCIES_ONLY)
    set(editor_targets UICreatorImageConversion UICreatorFontConversion UICreatorLanguageModels)
endif()
list(APPEND editor_targets ${ESPOS_UI_ADDITIONAL_TARGETS})
list(REMOVE_DUPLICATES editor_targets)
ExternalProject_Add(ESPOSUIDesignerNative
    # ExternalProject creates SOURCE_DIR while configuring. Keep its placeholder
    # in the build tree; Source.py alone creates the real Git checkout.
    SOURCE_DIR "${CMAKE_BINARY_DIR}/source-ready"
    BINARY_DIR "${native_build}"
    DEPENDS ESPOSUIDesignerSource
    DOWNLOAD_COMMAND "${Python3_EXECUTABLE}" "${bundle_root}/Source.py"
        --firmware-root "${firmware_root}" --offline
    UPDATE_COMMAND ""
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" ${configure_arguments}
    BUILD_COMMAND "${CMAKE_COMMAND}" --build "${native_build}"
        --target ${editor_targets} --parallel "${ESPOS_UI_BUILD_JOBS}"
    BUILD_ALWAYS ON
    INSTALL_COMMAND ""
    USES_TERMINAL_CONFIGURE TRUE
    USES_TERMINAL_BUILD TRUE)

set(stage_arguments --source "${upstream_root}" --build "${CMAKE_BINARY_DIR}"
    --bundle-root "${bundle_root}" --runtime "${ESPOS_UI_RUNTIME_DIRECTORY}")
if(ESPOS_UI_CRT_DIRECTORY)
    list(APPEND stage_arguments --crt "${ESPOS_UI_CRT_DIRECTORY}")
endif()
if(ESPOS_UI_STAGE_RUNTIME AND NOT ESPOS_UI_DEPENDENCIES_ONLY)
    add_custom_target(ESPOSUIDesignerBundle ALL
        COMMAND "${Python3_EXECUTABLE}" "${bundle_root}/Stage.py" ${stage_arguments}
        DEPENDS ESPOSUIDesignerNative
        COMMENT "Updating the UI Designer runtime launched by Project Creator"
        USES_TERMINAL VERBATIM)
else()
    add_custom_target(ESPOSUIDesignerBundle ALL DEPENDS ESPOSUIDesignerNative)
endif()
# Standard CMake/Visual Studio build entry points always finish by staging the
# whole successful build. No source modifications are made in the Git checkout.
foreach(editor_target IN LISTS editor_targets)
    add_custom_target(${editor_target} DEPENDS ESPOSUIDesignerBundle)
endforeach()

if(BUILD_TESTING)
    add_test(NAME ESPOSUIDesignerSource COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_source.py -v)
    add_test(NAME ESPOSUIDesignerStage COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_stage.py -v)
    add_test(NAME ESPOSUIDesignerVisualStudio COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_visual_studio_bridge.py -v)
    add_test(NAME ESPOSUIDesignerPipeline COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_pipeline.py -v)
    add_test(NAME ESPOSUIDesignerAdapter COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_editor_adapter.py -v)
    add_test(NAME ESPOSUIDesignerExportResources COMMAND "${Python3_EXECUTABLE}" -m unittest discover
        -s "${bundle_root}/tests" -p test_export_resources.py -v)
    if(ESPOS_UI_EXPORT_ADAPTER)
        add_test(NAME ESPOSUIDesignerNativeExport COMMAND "${CMAKE_BINARY_DIR}/bin/UICreatorESPOSExportTests.exe")
        set_tests_properties(ESPOSUIDesignerNativeExport PROPERTIES TIMEOUT 120
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
    endif()
    set_tests_properties(ESPOSUIDesignerSource ESPOSUIDesignerStage ESPOSUIDesignerVisualStudio ESPOSUIDesignerPipeline ESPOSUIDesignerAdapter ESPOSUIDesignerExportResources PROPERTIES TIMEOUT 120)
endif()

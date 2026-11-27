cmake_minimum_required(VERSION 3.22)
if(NOT ESPOS_ROOT OR (NOT FAT_TEST_GENERATED AND NOT FAT_TEST_UNCONFIGURED))
    message(FATAL_ERROR "Use run_sdk_validation.py to configure this isolated fixture")
endif()
# SDK's early component-requirements scan runs in a separate CMake process.
# Share the fixture's mode flags explicitly, as production main includes its
# generated settings rather than relying on arbitrary parent-scope variables.
file(WRITE "${CMAKE_CURRENT_LIST_DIR}/fat_test_options.cmake"
    "set(FAT_TEST_UNCONFIGURED ${FAT_TEST_UNCONFIGURED})\n"
    "set(FAT_TEST_LIBRARY_ONLY ${FAT_TEST_LIBRARY_ONLY})\n"
    "set(FAT_TEST_SEEDED ${FAT_TEST_SEEDED})\n")
list(APPEND EXTRA_COMPONENT_DIRS "${ESPOS_ROOT}/components/fat_filesystem")
if(NOT FAT_TEST_UNCONFIGURED)
    list(APPEND EXTRA_COMPONENT_DIRS "${FAT_TEST_GENERATED}/espos_fat_storage")
endif()
set(COMPONENTS main)
if(FAT_TEST_TRACE)
    list(APPEND EXTRA_COMPONENT_DIRS "${ESPOS_ROOT}/components/espos_trace")
    list(APPEND COMPONENTS espos_trace)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(fat_storage_sdk)
if(NOT FAT_TEST_UNCONFIGURED)
    include("${FAT_TEST_GENERATED}/espos_fat_image.cmake" OPTIONAL)
endif()

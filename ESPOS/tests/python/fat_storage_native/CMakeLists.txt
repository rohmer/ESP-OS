cmake_minimum_required(VERSION 3.22)
project(fat_storage_generated_tests LANGUAGES CXX)
if(NOT EXISTS "${FAT_STORAGE_GENERATED_DIR}/espos_fat_storage.cpp")
    message(FATAL_ERROR "Generate the helper with run_fat_storage_native.py first")
endif()
add_executable(fat_storage_generated_test tests.cpp "${FAT_STORAGE_GENERATED_DIR}/espos_fat_storage.cpp")
target_include_directories(fat_storage_generated_test PRIVATE fakes "${FAT_STORAGE_GENERATED_DIR}")
target_compile_features(fat_storage_generated_test PRIVATE cxx_std_20)
enable_testing()
add_test(NAME generated_sdspi_ownership COMMAND fat_storage_generated_test)

add_executable(fat_storage_startup_test startup_tests.cpp
    "${FAT_STORAGE_GENERATED_DIR}/espos_fat_storage.cpp"
    "${FAT_STORAGE_GENERATED_DIR}/espos_fat_startup.cpp")
target_include_directories(fat_storage_startup_test PRIVATE fakes "${FAT_STORAGE_GENERATED_DIR}")
target_compile_features(fat_storage_startup_test PRIVATE cxx_std_20)
add_test(NAME generated_startup_before_application COMMAND fat_storage_startup_test)

add_executable(fat_storage_managed_startup_test startup_managed_tests.cpp
    "${FAT_STORAGE_GENERATED_DIR}/espos_fat_storage.cpp"
    "${FAT_STORAGE_GENERATED_DIR}/espos_fat_startup.cpp")
target_include_directories(fat_storage_managed_startup_test PRIVATE fakes "${FAT_STORAGE_GENERATED_DIR}")
target_compile_features(fat_storage_managed_startup_test PRIVATE cxx_std_20)
target_compile_definitions(fat_storage_managed_startup_test PRIVATE ESPOS_ASPECT_MANAGED_STARTUP=1)
add_test(NAME generated_aspect_deferred_mount COMMAND fat_storage_managed_startup_test)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    add_executable(fat_storage_trace_startup_test startup_trace_tests.cpp
        "${FAT_STORAGE_GENERATED_DIR}/espos_fat_storage.cpp"
        "${FAT_STORAGE_GENERATED_DIR}/espos_fat_startup.cpp")
    target_include_directories(fat_storage_trace_startup_test PRIVATE fakes "${FAT_STORAGE_GENERATED_DIR}")
    target_compile_features(fat_storage_trace_startup_test PRIVATE cxx_std_20)
    add_test(NAME generated_trace_override_startup COMMAND fat_storage_trace_startup_test)
endif()

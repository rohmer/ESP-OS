cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ESPOSGpTimerContracts LANGUAGES CXX)
    enable_testing()
endif()

get_filename_component(drivers "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(driver_source "${drivers}/GPTimer/GpTimerDriver/GpTimerDriver.cpp")
foreach(mode IN ITEMS supported unsupported)
    add_executable(gptimer_contract_${mode} Main.cpp ${driver_source})
    target_compile_features(gptimer_contract_${mode} PRIVATE cxx_std_20)
    target_include_directories(gptimer_contract_${mode} PRIVATE
        "${drivers}" "${CMAKE_CURRENT_LIST_DIR}/fakes")
    if(mode STREQUAL "supported")
        target_sources(gptimer_contract_${mode} PRIVATE Fake.cpp)
        target_compile_definitions(gptimer_contract_${mode} PRIVATE SOC_GPTIMER_SUPPORTED=1)
    else()
        # No fake SDK function implementations are linked: unsupported code
        # must not retain any SDK handle-management or peripheral calls.
        target_compile_definitions(gptimer_contract_${mode} PRIVATE SOC_GPTIMER_SUPPORTED=0)
    endif()
    if(MSVC)
        target_compile_options(gptimer_contract_${mode} PRIVATE /W4 /WX /utf-8)
    else()
        target_compile_options(gptimer_contract_${mode} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME GpTimerContract_${mode} COMMAND gptimer_contract_${mode})
    set_tests_properties(GpTimerContract_${mode} PROPERTIES TIMEOUT 20)
endforeach()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    foreach(failure IN ITEMS stop disable delete)
        add_test(NAME GpTimerDestructor_${failure}_failure
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_LIST_DIR}/destructor_failure.py"
                "$<TARGET_FILE:gptimer_contract_supported>" "destructor_${failure}_failure")
        set_tests_properties(GpTimerDestructor_${failure}_failure PROPERTIES TIMEOUT 20)
    endforeach()
endif()

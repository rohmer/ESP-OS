cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ESPOSP4FramebufferContracts LANGUAGES C CXX)
    enable_testing()
endif()

get_filename_component(espos_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(grasp_root "${espos_root}/components/grasp")
add_library(p4_framebuffer_grasp STATIC
    "${grasp_root}/src/grasp/Allocation.cpp"
    "${grasp_root}/src/grasp/Diagnostics.cpp"
    "${grasp_root}/src/grasp/internal/PlatformGeneric.cpp"
    "${grasp_root}/src/grasp/internal/PlatformEsp32.cpp")
target_include_directories(p4_framebuffer_grasp PUBLIC "${CMAKE_CURRENT_LIST_DIR}/fakes" "${grasp_root}/include"
    PRIVATE "${grasp_root}/include/grasp" "${grasp_root}/include/grasp/internal")
target_compile_features(p4_framebuffer_grasp PUBLIC cxx_std_20)
target_compile_definitions(p4_framebuffer_grasp PUBLIC ESP_PLATFORM=1 GRASP_ENABLE_ADVANCED_DIAGNOSTICS=0)

add_executable(p4_framebuffer_contracts Main.cpp FakeSdk.cpp
    "${espos_root}/components/p4_framebuffer/src/BorrowedBuffers.c")
target_link_libraries(p4_framebuffer_contracts PRIVATE p4_framebuffer_grasp)
target_include_directories(p4_framebuffer_contracts PRIVATE
    "${espos_root}/Keyboard/include" "${espos_root}/components/p4_framebuffer/include")
set_target_properties(p4_framebuffer_contracts PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(MSVC)
    target_compile_options(p4_framebuffer_contracts PRIVATE /W4 /WX /utf-8 /UNDEBUG "$<$<COMPILE_LANGUAGE:CXX>:/EHsc>")
else()
    target_compile_options(p4_framebuffer_contracts PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
foreach(suite IN ITEMS requirements validation ownership)
    add_test(NAME P4Framebuffer_${suite} COMMAND p4_framebuffer_contracts ${suite})
    set_tests_properties(P4Framebuffer_${suite} PROPERTIES TIMEOUT 20)
endforeach()

foreach(variant IN ITEMS lf crlf reject non-p4)
    add_test(NAME P4Framebuffer_Component_${variant} COMMAND "${CMAKE_COMMAND}"
        "-DP4_COMPONENT_ROOT=${espos_root}/components/p4_framebuffer"
        "-DP4_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
        "-DP4_TEST_VARIANT=${variant}" -P "${CMAKE_CURRENT_LIST_DIR}/ComponentIntegration.cmake")
    set_tests_properties(P4Framebuffer_Component_${variant} PROPERTIES TIMEOUT 20)
endforeach()

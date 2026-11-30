cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ESPOSRgbFramebufferContracts LANGUAGES CXX)
    enable_testing()
endif()

get_filename_component(espos_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(grasp_root "${espos_root}/components/grasp")
add_library(framebuffer_grasp STATIC
    "${grasp_root}/src/grasp/Allocation.cpp"
    "${grasp_root}/src/grasp/Diagnostics.cpp"
    "${grasp_root}/src/grasp/internal/PlatformGeneric.cpp"
    "${grasp_root}/src/grasp/internal/PlatformEsp32.cpp")
target_include_directories(framebuffer_grasp PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}/fakes" "${grasp_root}/include"
    PRIVATE "${grasp_root}/include/grasp" "${grasp_root}/include/grasp/internal")
target_compile_features(framebuffer_grasp PUBLIC cxx_std_20)
target_compile_definitions(framebuffer_grasp PUBLIC ESP_PLATFORM=1 GRASP_ENABLE_ADVANCED_DIAGNOSTICS=0)

add_executable(rgb_framebuffer_contracts Main.cpp)
target_link_libraries(rgb_framebuffer_contracts PRIVATE framebuffer_grasp)
target_include_directories(rgb_framebuffer_contracts PRIVATE "${espos_root}/Keyboard/include")
if(MSVC)
    target_compile_options(rgb_framebuffer_contracts PRIVATE /W4 /WX /utf-8 /EHsc /UNDEBUG)
else()
    target_compile_options(rgb_framebuffer_contracts PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME RgbFramebuffer_Ownership COMMAND rgb_framebuffer_contracts)
set_tests_properties(RgbFramebuffer_Ownership PROPERTIES TIMEOUT 20)

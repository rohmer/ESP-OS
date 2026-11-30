cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ESPOSDisplayBufferContracts LANGUAGES CXX)
    enable_testing()
endif()

get_filename_component(espos_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(grasp_root "${espos_root}/components/grasp")
add_library(display_buffers_grasp STATIC
    "${grasp_root}/src/grasp/Allocation.cpp"
    "${grasp_root}/src/grasp/Diagnostics.cpp"
    "${grasp_root}/src/grasp/internal/PlatformGeneric.cpp"
    "${grasp_root}/src/grasp/internal/PlatformEsp32.cpp")
target_include_directories(display_buffers_grasp PUBLIC
    "${grasp_root}/include" "${grasp_root}/tests/native/fakes"
    PRIVATE "${grasp_root}/include/grasp" "${grasp_root}/include/grasp/internal")
target_compile_features(display_buffers_grasp PUBLIC cxx_std_20)
target_compile_definitions(display_buffers_grasp PUBLIC ESP_PLATFORM=1 GRASP_ENABLE_ADVANCED_DIAGNOSTICS=0)

foreach(variant IN ITEMS Default Internal Psram)
    add_executable(display_buffers_${variant} Main.cpp)
    target_link_libraries(display_buffers_${variant} PRIVATE display_buffers_grasp)
    target_include_directories(display_buffers_${variant} PRIVATE "${espos_root}/Keyboard/include")
    if(variant STREQUAL "Internal")
        target_compile_definitions(display_buffers_${variant} PRIVATE ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM=0)
    elseif(variant STREQUAL "Psram")
        target_compile_definitions(display_buffers_${variant} PRIVATE ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM=1)
    endif()
    if(MSVC)
        target_compile_options(display_buffers_${variant} PRIVATE /W4 /WX /utf-8 /EHsc /UNDEBUG)
    else()
        target_compile_options(display_buffers_${variant} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME DisplayBuffers_${variant} COMMAND display_buffers_${variant})
    set_tests_properties(DisplayBuffers_${variant} PROPERTIES TIMEOUT 20)
endforeach()

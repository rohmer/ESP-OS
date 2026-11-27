cmake_minimum_required(VERSION 3.22)

if(COMMAND idf_component_register)
    idf_component_register(
        SRCS "src/Aspect.cpp"
        INCLUDE_DIRS "include"
        REQUIRES grasp
        PRIV_REQUIRES esp_timer)
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
else()
    # Aspect orchestrates actual FreeRTOS tasks. Native builds exist only for
    # the deterministic host-test port, supplied explicitly by the test suite.
    if(NOT ASPECT_TEST_PORT_INCLUDE_DIR)
        message(FATAL_ERROR "Aspect requires ESP-IDF/FreeRTOS. Native tests must set ASPECT_TEST_PORT_INCLUDE_DIR.")
    endif()
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        project(Aspect VERSION 0.1.0 LANGUAGES CXX)
    endif()
    if(NOT TARGET grasp::grasp)
        add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../grasp" "${CMAKE_CURRENT_BINARY_DIR}/grasp")
    endif()
    add_library(aspect STATIC "src/Aspect.cpp" ${ASPECT_TEST_PORT_SOURCES})
    add_library(aspect::aspect ALIAS aspect)
    target_include_directories(aspect PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include"
        "${ASPECT_TEST_PORT_INCLUDE_DIR}" PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src")
    target_compile_features(aspect PUBLIC cxx_std_20)
    target_link_libraries(aspect PUBLIC grasp::grasp)
    find_package(Threads REQUIRED)
    target_link_libraries(aspect PRIVATE Threads::Threads)
endif()

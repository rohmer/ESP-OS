if(NOT COMMAND idf_component_register)
    cmake_minimum_required(VERSION 3.22)
    add_library(grasp STATIC "src/grasp/Allocation.cpp" "src/grasp/Diagnostics.cpp"
        "src/grasp/internal/PlatformGeneric.cpp" "src/grasp/internal/PlatformEsp32.cpp")
    add_library(grasp::grasp ALIAS grasp)
    target_include_directories(grasp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/include"
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include/grasp"
                "${CMAKE_CURRENT_SOURCE_DIR}/include/grasp/internal")
    target_compile_features(grasp PUBLIC cxx_std_20)
    option(GRASP_ENABLE_ADVANCED_DIAGNOSTICS "Track Grasp allocation diagnostics" OFF)
    target_compile_definitions(grasp PUBLIC GRASP_ENABLE_ADVANCED_DIAGNOSTICS=$<BOOL:${GRASP_ENABLE_ADVANCED_DIAGNOSTICS}>)
    return()
endif()

# Retain the SDK's PSRAM Kconfig/startup component in minimal dependency
# closures. This makes CONFIG_SPIRAM available without enabling it by default;
# initialization and board settings remain owned by ESP-IDF.
set(grasp_private_requires esp_psram)
idf_build_get_property(grasp_target IDF_TARGET)
if(grasp_target STREQUAL "linux")
    set(grasp_private_requires "")
endif()
idf_component_register(
    SRCS "src/grasp/Allocation.cpp" "src/grasp/Diagnostics.cpp"
         "src/grasp/internal/PlatformEsp32.cpp"
    INCLUDE_DIRS "include" "third_party/nlohmann/include"
    PRIV_INCLUDE_DIRS "include/grasp" "include/grasp/internal"
    REQUIRES freertos esp_common heap esp_hw_support
    PRIV_REQUIRES ${grasp_private_requires})

# Optional FreeRTOS/PMR/nlohmann JSON adapters are header-only. The pinned JSON
# dependency is bundled, but only parsed when grasp/json/Json.h is included.
# GRASP_NLOHMANN_JSON v1
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
if(CONFIG_GRASP_ENABLE_ADVANCED_DIAGNOSTICS)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC GRASP_ENABLE_ADVANCED_DIAGNOSTICS=1)
else()
    target_compile_definitions(${COMPONENT_LIB} PUBLIC GRASP_ENABLE_ADVANCED_DIAGNOSTICS=0)
endif()

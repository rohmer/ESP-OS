cmake_minimum_required(VERSION 3.22)
if(NOT COMMAND idf_component_register)
    message(FATAL_ERROR "fat_filesystem is an ESP-IDF-native component; use the SDK FatFs/VFS backend")
endif()
idf_component_register(SRCS src/Volume.cpp INCLUDE_DIRS include
    REQUIRES fatfs vfs esp_driver_sdmmc esp_driver_sdspi
    PRIV_REQUIRES esp_partition)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

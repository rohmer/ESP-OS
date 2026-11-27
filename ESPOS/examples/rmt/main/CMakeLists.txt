get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
idf_component_register(SRCS "main.cpp"
    "${ESPOS_ROOT}/components/Drivers/RMT/RmtDriver/RmtDriver.cpp"
    INCLUDE_DIRS "${ESPOS_ROOT}/components/Drivers"
    REQUIRES esp_driver_rmt esp_driver_gpio freertos log)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

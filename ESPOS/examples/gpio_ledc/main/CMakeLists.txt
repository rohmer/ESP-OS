get_filename_component(ESPOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
idf_component_register(SRCS "main.cpp"
    "${ESPOS_ROOT}/components/Drivers/GPIO/GpioDriver/GpioDriver.cpp"
    "${ESPOS_ROOT}/components/Drivers/LEDC/LedcDriver/LedcDriver.cpp"
    INCLUDE_DIRS "${ESPOS_ROOT}/components/Drivers"
    REQUIRES esp_driver_gpio esp_driver_ledc freertos log)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

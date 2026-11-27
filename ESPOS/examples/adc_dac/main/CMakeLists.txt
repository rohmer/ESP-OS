get_filename_component(espos_drivers "${CMAKE_CURRENT_LIST_DIR}/../../../components/Drivers" ABSOLUTE)
idf_component_register(SRCS "main.cpp"
    "${espos_drivers}/ADC/AdcDriver/AdcDriver.cpp"
    "${espos_drivers}/DAC/DacDriver/DacDriver.cpp"
    INCLUDE_DIRS "${espos_drivers}"
    REQUIRES esp_adc esp_driver_dac freertos log)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

idf_build_get_property(espos_build_dir BUILD_DIR)
include("${espos_build_dir}/generated/espos_components.cmake")
# ESPOS_NATIVE_PERIPHERALS v1
# These wrappers are available to application code without creating hardware
# instances at boot. Sensor implementations remain selected by the YAML.
idf_component_register(SRCS ${ESPOS_DRIVER_SOURCES}
                           "ADC/AdcDriver/AdcDriver.cpp"
                           "DAC/DacDriver/DacDriver.cpp"
                           "GPTimer/GpTimerDriver/GpTimerDriver.cpp"
                           "TWAI/TwaiController/TwaiController.cpp"
                           "GPIO/GpioDriver/GpioDriver.cpp"
                           "LEDC/LedcDriver/LedcDriver.cpp"
                           "RMT/RmtDriver/RmtDriver.cpp"
                           "PCNT/PcntDriver/PcntDriver.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc esp_driver_dac esp_driver_gptimer esp_driver_gpio
                                esp_driver_ledc esp_driver_rmt esp_driver_pcnt
                                esp_driver_i2c esp_driver_i2s esp_driver_spi esp_driver_twai esp_driver_uart
                       PRIV_REQUIRES esp_timer)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

if(ESPOS_USE_SPARKFUN_GNSS)
    FetchContent_Declare(sparkfun_ublox_gnss_v4
        URL https://codeload.github.com/sparkfun/SparkFun_u-blox_GNSS_v4/zip/refs/tags/v4.1.1
        URL_HASH SHA256=dc16d82cf251ce6d4ef8b330f5b3668dbb0ad6fa2a46293058daceae89d574d9
        SOURCE_SUBDIR src)
    FetchContent_MakeAvailable(sparkfun_ublox_gnss_v4)
    target_sources(${COMPONENT_LIB} PRIVATE
        "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/u-blox_GNSS.cpp"
        "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/sfe_debug.cpp"
        "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/sfe_bus_esp_idf.cpp")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src")
endif()

if(ESPOS_USE_BME680)
    FetchContent_Declare(bosch_bme68x
        URL https://codeload.github.com/boschsensortec/BME68x_SensorAPI/zip/refs/tags/v4.4.8
        URL_HASH SHA256=2a95115e61407422e85a59bf574c65d7339138620bf2cf8594a2ecdf2b352fae)
    FetchContent_MakeAvailable(bosch_bme68x)
    target_sources(${COMPONENT_LIB} PRIVATE "${bosch_bme68x_SOURCE_DIR}/bme68x.c")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${bosch_bme68x_SOURCE_DIR}")
    set_source_files_properties(
        "I2C/Bme680Driver/Bme680Driver.cpp"
        "${bosch_bme68x_SOURCE_DIR}/bme68x.c"
        PROPERTIES COMPILE_DEFINITIONS BME68X_INTF_RET_TYPE=int)
endif()

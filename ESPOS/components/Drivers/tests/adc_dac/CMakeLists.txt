cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ESPOSAdcDacContracts LANGUAGES CXX)
    enable_testing()
endif()
get_filename_component(adc_dac_drivers "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
foreach(mode IN ITEMS curve line uncalibrated unsupported wide)
    add_executable(adc_dac_${mode} Main.cpp FakeSdk.cpp
        "${adc_dac_drivers}/ADC/AdcDriver/AdcDriver.cpp"
        "${adc_dac_drivers}/DAC/DacDriver/DacDriver.cpp")
    target_include_directories(adc_dac_${mode} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes" "${adc_dac_drivers}")
    target_compile_features(adc_dac_${mode} PRIVATE cxx_std_20)
    if(mode STREQUAL "curve")
        target_compile_definitions(adc_dac_${mode} PRIVATE SOC_ADC_SUPPORTED=1 SOC_DAC_SUPPORTED=1
            ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED=1 ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED=0 CONFIG_IDF_TARGET_ESP32=0)
    elseif(mode STREQUAL "line")
        target_compile_definitions(adc_dac_${mode} PRIVATE SOC_ADC_SUPPORTED=1 SOC_DAC_SUPPORTED=1
            ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED=0 ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED=1 CONFIG_IDF_TARGET_ESP32=1)
    elseif(mode STREQUAL "uncalibrated")
        target_compile_definitions(adc_dac_${mode} PRIVATE SOC_ADC_SUPPORTED=1 SOC_DAC_SUPPORTED=1
            ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED=0 ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED=0 CONFIG_IDF_TARGET_ESP32=0)
    elseif(mode STREQUAL "wide")
        target_compile_definitions(adc_dac_${mode} PRIVATE SOC_ADC_SUPPORTED=1 SOC_DAC_SUPPORTED=1
            ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED=0 ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED=0 CONFIG_IDF_TARGET_ESP32=0
            SOC_ADC_RTC_MIN_BITWIDTH=17 SOC_ADC_RTC_MAX_BITWIDTH=17)
    else()
        # Real ESP32-S3/P4 headers omit SOC_DAC_SUPPORTED rather than defining zero.
        target_compile_definitions(adc_dac_${mode} PRIVATE SOC_ADC_SUPPORTED=0 CONFIG_IDF_TARGET_ESP32=0)
    endif()
    if(MSVC)
        target_compile_options(adc_dac_${mode} PRIVATE /W4 /WX /utf-8 /EHsc)
    else()
        target_compile_options(adc_dac_${mode} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(mode STREQUAL "unsupported")
        add_test(NAME AdcDacUnsupported COMMAND adc_dac_${mode} unsupported)
    elseif(mode STREQUAL "wide")
        add_test(NAME AdcWideBitWidth COMMAND adc_dac_${mode} adc_width_limits)
    else()
        foreach(scenario IN ITEMS adc_basic adc_calibration adc_failures dac_basic dac_failures)
            add_test(NAME AdcDac_${mode}_${scenario} COMMAND adc_dac_${mode} ${scenario})
        endforeach()
    endif()
endforeach()

#include "ADC/AdcDriver/AdcDriver.h"
#include "DAC/DacDriver/DacDriver.h"
#include "FakeSdk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>

using espos::drivers::AdcDriver;
using espos::drivers::DacDriver;
unsigned checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { \
    std::fprintf(stderr, "Contract failed line %u: %s\n", __LINE__, #expression); std::abort(); } } while (false)
static_assert(!std::is_copy_constructible_v<AdcDriver> && !std::is_move_constructible_v<AdcDriver>);
static_assert(!std::is_copy_constructible_v<DacDriver> && !std::is_move_constructible_v<DacDriver>);

#if SOC_ADC_SUPPORTED
void adc_width_limits()
{
    for (const int width : {0, 17}) {
        fake::reset();
        AdcDriver driver;
        CHECK(driver.open() == ESP_OK);
        AdcDriver::ChannelConfig config;
        config.bitwidth = static_cast<adc_bitwidth_t>(width);
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_OK);
        CHECK(static_cast<int>(fake::state.last_channel.bitwidth) == width);
        CHECK(driver.close() == ESP_OK);
    }
    for (const int width : {8, 12, 16, 18, 31}) {
        fake::reset();
        AdcDriver driver;
        CHECK(driver.open() == ESP_OK);
        AdcDriver::ChannelConfig config;
        config.bitwidth = static_cast<adc_bitwidth_t>(width);
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_ERR_INVALID_ARG);
        CHECK(fake::state.config_adc_calls == 0);
        CHECK(driver.close() == ESP_OK);
    }
}

void adc_basic()
{
    fake::reset();
    AdcDriver driver;
    CHECK(AdcDriver::supported());
    int value = 777;
    CHECK(driver.read_raw(ADC_CHANNEL_0, value) == ESP_ERR_INVALID_STATE && value == 777);
    CHECK(driver.configure_channel(ADC_CHANNEL_0) == ESP_ERR_INVALID_STATE);
    CHECK(driver.close() == ESP_OK);
    AdcDriver::Config bad;
    bad.unit = static_cast<adc_unit_t>(-1);
    CHECK(driver.open(bad) == ESP_ERR_INVALID_ARG && fake::state.new_adc_calls == 0);
    CHECK(driver.open() == ESP_OK && driver.is_open() && driver.native_handle());
    CHECK(driver.open() == ESP_ERR_INVALID_STATE && fake::state.new_adc_calls == 1);
    CHECK(driver.configure_channel(ADC_CHANNEL_8) == ESP_ERR_INVALID_ARG);
    CHECK(driver.read_raw(ADC_CHANNEL_0, value) == ESP_ERR_INVALID_STATE);
    AdcDriver::ChannelConfig config;
    config.bitwidth = static_cast<adc_bitwidth_t>(8);
    CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_ERR_INVALID_ARG);
    config = {};
    config.calibration = static_cast<AdcDriver::Calibration>(9);
    CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_ERR_INVALID_ARG);
    config = {};
    adc_channel_t output = ADC_CHANNEL_9;
    CHECK(driver.configure_gpio(15, config, &output) == ESP_ERR_INVALID_ARG && output == ADC_CHANNEL_9);
    CHECK(driver.configure_gpio(99, config, &output) == ESP_ERR_NOT_FOUND && output == ADC_CHANNEL_9);
    CHECK(driver.configure_gpio(5, config, &output) == ESP_OK && output == ADC_CHANNEL_1);
    CHECK(driver.channel_configured(ADC_CHANNEL_1) && !driver.channel_calibrated(ADC_CHANNEL_1));
    CHECK(driver.configure_channel(ADC_CHANNEL_1, config) == ESP_ERR_INVALID_STATE);
    CHECK(fake::state.last_channel.atten == ADC_ATTEN_DB_12 && fake::state.last_channel.bitwidth == ADC_BITWIDTH_DEFAULT);
    CHECK(driver.read_millivolts(ADC_CHANNEL_1, value) == ESP_ERR_NOT_SUPPORTED && value == 777);
    CHECK(fake::state.read_adc_calls == 0);
    fake::state.read_adc = ESP_ERR_TIMEOUT;
    CHECK(driver.read_raw(ADC_CHANNEL_1, value) == ESP_ERR_TIMEOUT && value == 777);
    fake::state.read_adc = ESP_OK;
    CHECK(driver.read_raw(ADC_CHANNEL_1, value) == ESP_OK && value == 2047);
    CHECK(driver.close() == ESP_OK && !driver.is_open() && !driver.native_handle());
    CHECK(driver.close() == ESP_OK && fake::state.delete_adc_calls == 1);
    CHECK(!driver.channel_configured(ADC_CHANNEL_1));
    AdcDriver::Config second;
    second.unit = ADC_UNIT_2;
    CHECK(driver.open(second) == ESP_OK);
    CHECK(driver.configure_channel(ADC_CHANNEL_9) == ESP_OK);
    CHECK(driver.close() == ESP_OK && fake::state.live_adc == 0 && fake::state.live_cali == 0);
}

void adc_calibration()
{
    fake::reset();
    AdcDriver driver;
    CHECK(driver.open() == ESP_OK);
    AdcDriver::ChannelConfig config;
    config.calibration = AdcDriver::Calibration::required;
    config.attenuation = ADC_ATTEN_DB_6;
    config.bitwidth = ADC_BITWIDTH_12;
    config.default_vref_mv = 1100;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED || ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_OK && driver.channel_calibrated(ADC_CHANNEL_0));
    CHECK(fake::state.create_cali_calls == 1 && fake::state.live_cali == 1);
    CHECK(fake::state.last_cali_atten == ADC_ATTEN_DB_6 && fake::state.last_cali_width == ADC_BITWIDTH_12);
#if CONFIG_IDF_TARGET_ESP32
    CHECK(fake::state.last_vref == 1100);
#endif
    int value = 31337;
    CHECK(driver.read_millivolts(ADC_CHANNEL_0, value) == ESP_OK && value == 1023);
    fake::state.read_adc = ESP_ERR_TIMEOUT;
    value = 31337;
    CHECK(driver.read_millivolts(ADC_CHANNEL_0, value) == ESP_ERR_TIMEOUT && value == 31337);
    fake::state.read_adc = ESP_OK;
    fake::state.convert = ESP_FAIL;
    CHECK(driver.read_millivolts(ADC_CHANNEL_0, value) == ESP_FAIL && value == 31337);
    fake::state.convert = ESP_OK;
    config.calibration = AdcDriver::Calibration::optional;
    fake::state.create_cali = ESP_ERR_NOT_SUPPORTED;
    CHECK(driver.configure_channel(ADC_CHANNEL_1, config) == ESP_OK && !driver.channel_calibrated(ADC_CHANNEL_1));
    CHECK(driver.read_millivolts(ADC_CHANNEL_1, value) == ESP_ERR_NOT_SUPPORTED);
    config.calibration = AdcDriver::Calibration::required;
    const auto before = fake::state.config_adc_calls;
    CHECK(driver.configure_channel(ADC_CHANNEL_2, config) == ESP_ERR_NOT_SUPPORTED);
    CHECK(fake::state.config_adc_calls == before);
    config.calibration = AdcDriver::Calibration::optional;
    fake::state.create_cali = ESP_ERR_NO_MEM;
    CHECK(driver.configure_channel(ADC_CHANNEL_2, config) == ESP_ERR_NO_MEM);
    CHECK(fake::state.config_adc_calls == before && !driver.channel_configured(ADC_CHANNEL_2));
#else
    CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_ERR_NOT_SUPPORTED);
    CHECK(!driver.channel_configured(ADC_CHANNEL_0) && fake::state.config_adc_calls == 0);
    config.calibration = AdcDriver::Calibration::optional;
    CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_OK);
    CHECK(!driver.channel_calibrated(ADC_CHANNEL_0));
    int value = 31337;
    CHECK(driver.read_millivolts(ADC_CHANNEL_0, value) == ESP_ERR_NOT_SUPPORTED && value == 31337);
#endif
    CHECK(driver.close() == ESP_OK && fake::state.live_cali == 0 && fake::state.live_adc == 0);
}

void adc_failures()
{
    fake::reset();
    {
        AdcDriver driver;
        fake::state.new_adc = ESP_ERR_NO_MEM;
        CHECK(driver.open() == ESP_ERR_NO_MEM && !driver.native_handle());
        fake::state.new_adc = ESP_OK;
        CHECK(driver.open() == ESP_OK);
        AdcDriver::ChannelConfig config;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED || ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        config.calibration = AdcDriver::Calibration::required;
#endif
        fake::state.config_adc = ESP_FAIL;
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_FAIL);
        CHECK(fake::state.live_cali == 0 && driver.is_open());
        fake::state.config_adc = ESP_OK;
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_OK);
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED || ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        CHECK(driver.configure_channel(ADC_CHANNEL_1, config) == ESP_OK);
        fake::state.delete_cali = ESP_FAIL;
        CHECK(driver.close() == ESP_FAIL && !driver.is_open() && driver.native_handle());
        CHECK(fake::state.delete_adc_calls == 0 && fake::state.live_cali == 2);
        int value = 4;
        CHECK(driver.read_raw(ADC_CHANNEL_0, value) == ESP_ERR_INVALID_STATE && value == 4);
        CHECK(driver.configure_channel(ADC_CHANNEL_2) == ESP_ERR_INVALID_STATE);
        fake::state.delete_cali = ESP_OK;
#endif
        fake::state.delete_adc = ESP_FAIL;
        CHECK(driver.close() == ESP_FAIL && driver.native_handle());
        CHECK(fake::state.live_cali == 0 && fake::state.live_adc == 1);
        fake::state.delete_adc = ESP_OK;
        CHECK(driver.close() == ESP_OK && !driver.native_handle());
        CHECK(driver.open() == ESP_OK);
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_OK);
    }
    CHECK(fake::state.live_adc == 0 && fake::state.live_cali == 0);
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED || ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    {
        AdcDriver driver;
        CHECK(driver.open() == ESP_OK);
        AdcDriver::ChannelConfig config;
        config.calibration = AdcDriver::Calibration::required;
        fake::state.config_adc = ESP_FAIL;
        fake::state.delete_cali = ESP_FAIL;
        CHECK(driver.configure_channel(ADC_CHANNEL_0, config) == ESP_FAIL);
        CHECK(!driver.is_open() && fake::state.live_cali == 1);
        fake::state.delete_cali = ESP_OK;
        CHECK(driver.close() == ESP_OK && fake::state.live_cali == 0 && fake::state.live_adc == 0);
    }
#endif
}

void dac_basic()
{
    fake::reset();
    DacDriver driver;
    CHECK(DacDriver::supported());
    CHECK(driver.write(128) == ESP_ERR_INVALID_STATE);
    DacDriver::Config config;
    config.channel = -1;
    CHECK(driver.open(config) == ESP_ERR_INVALID_ARG && fake::state.new_dac_calls == 0);
    config.channel = 0; config.initial_value = 256;
    CHECK(driver.open(config) == ESP_ERR_INVALID_ARG && fake::state.new_dac_calls == 0);
    config.channel = 1; config.initial_value = 64;
    CHECK(driver.open(config) == ESP_OK && driver.is_open() && driver.native_handle());
    CHECK(fake::state.last_dac == 64 && fake::state.output_dac_calls == 1);
    CHECK(driver.open(config) == ESP_ERR_INVALID_STATE);
    CHECK(driver.write(-1) == ESP_ERR_INVALID_ARG && driver.write(256) == ESP_ERR_INVALID_ARG);
    CHECK(fake::state.output_dac_calls == 1);
    CHECK(driver.write(0) == ESP_OK && fake::state.last_dac == 0);
    CHECK(driver.write(255) == ESP_OK && fake::state.last_dac == 255);
    fake::state.output_dac = ESP_FAIL;
    CHECK(driver.write(128) == ESP_FAIL && driver.is_open());
    fake::state.output_dac = ESP_OK;
    fake::state.delete_dac = ESP_FAIL;
    CHECK(driver.close() == ESP_FAIL && !driver.is_open() && driver.native_handle());
    CHECK(driver.write(0) == ESP_ERR_INVALID_STATE);
    fake::state.delete_dac = ESP_OK;
    CHECK(driver.close() == ESP_OK && !driver.native_handle());
    CHECK(driver.close() == ESP_OK && fake::state.live_dac == 0);
}

void dac_failures()
{
    fake::reset();
    {
        DacDriver driver;
        fake::state.new_dac = ESP_ERR_NO_MEM;
        CHECK(driver.open() == ESP_ERR_NO_MEM && !driver.native_handle());
        CHECK(fake::state.output_dac_calls == 0);
        fake::state.new_dac = ESP_OK;
        fake::state.output_dac = ESP_FAIL;
        CHECK(driver.open() == ESP_FAIL && !driver.native_handle() && fake::state.live_dac == 0);
        CHECK(fake::state.delete_dac_calls == 1);
        fake::state.delete_dac = ESP_ERR_INVALID_STATE;
        CHECK(driver.open() == ESP_ERR_INVALID_STATE && !driver.is_open() && driver.native_handle());
        CHECK(driver.open() == ESP_ERR_INVALID_STATE && driver.write(1) == ESP_ERR_INVALID_STATE);
        CHECK(fake::state.live_dac == 1);
        fake::state.delete_dac = ESP_OK;
        CHECK(driver.close() == ESP_OK && fake::state.live_dac == 0);
        fake::state.output_dac = ESP_OK;
        CHECK(driver.open() == ESP_OK);
    }
    CHECK(fake::state.live_dac == 0);
}
#endif

void unsupported()
{
    fake::reset();
    AdcDriver adc;
    DacDriver dac;
    CHECK(!AdcDriver::supported() && !DacDriver::supported());
    CHECK(adc.open() == ESP_ERR_NOT_SUPPORTED && dac.open() == ESP_ERR_NOT_SUPPORTED);
    CHECK(!adc.is_open() && !dac.is_open() && !adc.native_handle() && !dac.native_handle());
    int value = 991;
    CHECK(adc.read_raw(ADC_CHANNEL_0, value) == ESP_ERR_NOT_SUPPORTED && value == 991);
    CHECK(adc.read_millivolts(ADC_CHANNEL_0, value) == ESP_ERR_NOT_SUPPORTED && value == 991);
    CHECK(adc.configure_channel(ADC_CHANNEL_0) == ESP_ERR_NOT_SUPPORTED);
    CHECK(adc.configure_gpio(4, {}) == ESP_ERR_NOT_SUPPORTED);
    CHECK(dac.write(0) == ESP_ERR_NOT_SUPPORTED);
    CHECK(adc.close() == ESP_OK && dac.close() == ESP_OK);
    CHECK(fake::state.new_adc_calls == 0 && fake::state.new_dac_calls == 0);
}

int main(int argc, char** argv)
{
    CHECK(argc == 2);
#if SOC_ADC_SUPPORTED
    if (!std::strcmp(argv[1], "adc_width_limits")) adc_width_limits();
    else if (!std::strcmp(argv[1], "adc_basic")) adc_basic();
    else if (!std::strcmp(argv[1], "adc_calibration")) adc_calibration();
    else if (!std::strcmp(argv[1], "adc_failures")) adc_failures();
    else if (!std::strcmp(argv[1], "dac_basic")) dac_basic();
    else if (!std::strcmp(argv[1], "dac_failures")) dac_failures();
    else CHECK(false);
#else
    CHECK(!std::strcmp(argv[1], "unsupported")); unsupported();
#endif
    CHECK(fake::state.live_adc == 0 && fake::state.live_cali == 0 && fake::state.live_dac == 0);
    std::printf("ADC/DAC contracts passed: %u checks\n", checks);
    return 0;
}

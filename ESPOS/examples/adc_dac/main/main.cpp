#include "ADC/AdcDriver/AdcDriver.h"
#include "DAC/DacDriver/DacDriver.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

extern "C" void app_main()
{
    using espos::drivers::AdcDriver;
    using espos::drivers::DacDriver;
    AdcDriver adc;
    adc_unit_t unit{};
    adc_channel_t channel{};
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(CONFIG_EXAMPLE_ADC_GPIO, &unit, &channel));
    AdcDriver::Config config;
    config.unit = unit;
    ESP_ERROR_CHECK(adc.open(config));
    AdcDriver::ChannelConfig input;
#if CONFIG_EXAMPLE_ADC_CALIBRATION
    input.calibration = AdcDriver::Calibration::optional;
    input.default_vref_mv = CONFIG_EXAMPLE_ADC_DEFAULT_VREF_MV;
#endif
    ESP_ERROR_CHECK(adc.configure_channel(channel, input));

    DacDriver dac;
    DacDriver::Config output;
    output.channel = CONFIG_EXAMPLE_DAC_CHANNEL;
    output.initial_value = 0;
    const auto dac_result = dac.open(output);
    if (dac_result != ESP_OK && dac_result != ESP_ERR_NOT_SUPPORTED) ESP_ERROR_CHECK(dac_result);
    if (dac_result == ESP_ERR_NOT_SUPPORTED) ESP_LOGI("adc_dac", "No native DAC on this target; ADC sampling continues");

    for (int sample = 0; sample < 10; ++sample) {
        int value = 0;
        const auto result = adc.channel_calibrated(channel) ? adc.read_millivolts(channel, value) : adc.read_raw(channel, value);
        if (result == ESP_OK) {
            ESP_LOGI("adc_dac", "GPIO %d: %d %s", CONFIG_EXAMPLE_ADC_GPIO, value,
                adc.channel_calibrated(channel) ? "mV" : "raw ADC code");
        } else {
            ESP_LOGW("adc_dac", "Sample failed: %s", esp_err_to_name(result));
        }
        if (dac.is_open()) ESP_ERROR_CHECK(dac.write(sample * 25));
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_ERROR_CHECK(dac.close());
    ESP_ERROR_CHECK(adc.close());
}

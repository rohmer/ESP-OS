#pragma once
#include <array>
#include "esp_adc/adc_oneshot.h"
#if SOC_DAC_SUPPORTED
#include "driver/dac_oneshot.h"
#endif
namespace fake {
struct State {
    esp_err_t new_adc = ESP_OK, config_adc = ESP_OK, read_adc = ESP_OK, delete_adc = ESP_OK;
    esp_err_t create_cali = ESP_OK, delete_cali = ESP_OK, convert = ESP_OK;
    esp_err_t new_dac = ESP_OK, output_dac = ESP_OK, delete_dac = ESP_OK;
    int new_adc_calls = 0, config_adc_calls = 0, read_adc_calls = 0, delete_adc_calls = 0;
    int create_cali_calls = 0, delete_cali_calls = 0, convert_calls = 0;
    int new_dac_calls = 0, output_dac_calls = 0, delete_dac_calls = 0;
    int raw = 2047, last_dac = -1, live_adc = 0, live_cali = 0, live_dac = 0;
    adc_oneshot_unit_init_cfg_t last_unit{};
    adc_oneshot_chan_cfg_t last_channel{};
    adc_channel_t last_config_channel = ADC_CHANNEL_0;
    adc_channel_t last_cali_channel = ADC_CHANNEL_0;
    adc_atten_t last_cali_atten = ADC_ATTEN_DB_0;
    adc_bitwidth_t last_cali_width = ADC_BITWIDTH_DEFAULT;
    std::uint32_t last_vref = 0;
};
extern State state;
void reset();
}

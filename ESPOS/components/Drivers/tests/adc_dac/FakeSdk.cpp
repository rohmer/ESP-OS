#include "FakeSdk.h"
#include <cstdlib>
namespace fake {
State state;
std::array<adc_oneshot_unit_ctx_t, 2> units{};
std::array<adc_cali_scheme_t, 24> calibrations{};
#if SOC_DAC_SUPPORTED
std::array<dac_oneshot_s, 2> dacs{};
#endif
void reset() {
    if (state.live_adc || state.live_cali || state.live_dac) std::abort();
    state = {}; units = {}; calibrations = {};
#if SOC_DAC_SUPPORTED
    dacs = {};
#endif
}
}
using fake::state;
esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t* config, adc_oneshot_unit_handle_t* output) {
    ++state.new_adc_calls; state.last_unit = *config;
    if (state.new_adc != ESP_OK) return state.new_adc;
    auto& unit = fake::units[static_cast<unsigned>(config->unit_id)];
    if (unit.live) return ESP_ERR_NOT_FOUND;
    unit.live = true; unit.unit = config->unit_id; ++state.live_adc; *output = &unit;
    return ESP_OK;
}
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, adc_channel_t channel, const adc_oneshot_chan_cfg_t* config) {
    if (!handle || !handle->live) std::abort();
    ++state.config_adc_calls; state.last_channel = *config; state.last_config_channel = channel;
    return state.config_adc;
}
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t handle, adc_channel_t, int* output) {
    if (!handle || !handle->live) std::abort();
    ++state.read_adc_calls; *output = state.raw;
    return state.read_adc;
}
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t handle) {
    if (!handle || !handle->live) std::abort();
    for (const auto& cal : fake::calibrations) if (cal.live && cal.unit == handle->unit) std::abort();
    ++state.delete_adc_calls;
    if (state.delete_adc != ESP_OK) return state.delete_adc;
    handle->live = false; --state.live_adc; return ESP_OK;
}
esp_err_t adc_oneshot_io_to_channel(int gpio, adc_unit_t* unit, adc_channel_t* channel) {
    if (gpio == 4) { *unit = ADC_UNIT_1; *channel = ADC_CHANNEL_0; return ESP_OK; }
    if (gpio == 5) { *unit = ADC_UNIT_1; *channel = ADC_CHANNEL_1; return ESP_OK; }
    if (gpio == 15) { *unit = ADC_UNIT_2; *channel = ADC_CHANNEL_0; return ESP_OK; }
    return ESP_ERR_NOT_FOUND;
}
esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t handle, int raw, int* output) {
    if (!handle || !handle->live) std::abort();
    ++state.convert_calls; *output = raw / 2; return state.convert;
}
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED || ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
static esp_err_t create_calibration(int scheme, adc_unit_t unit, adc_cali_handle_t* output) {
    ++state.create_cali_calls;
    if (state.create_cali != ESP_OK) return state.create_cali;
    for (auto& item : fake::calibrations) if (!item.live) {
        item.live = true; item.scheme = scheme; item.unit = unit; *output = &item; ++state.live_cali; return ESP_OK;
    }
    return ESP_ERR_NO_MEM;
}
static esp_err_t delete_calibration(int scheme, adc_cali_handle_t handle) {
    if (!handle || !handle->live || handle->scheme != scheme) std::abort();
    ++state.delete_cali_calls;
    if (state.delete_cali != ESP_OK) return state.delete_cali;
    handle->live = false; --state.live_cali; return ESP_OK;
}
#endif
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t* config, adc_cali_handle_t* output) {
    state.last_cali_channel = config->chan; state.last_cali_atten = config->atten; state.last_cali_width = config->bitwidth;
    return create_calibration(1, config->unit_id, output);
}
esp_err_t adc_cali_delete_scheme_curve_fitting(adc_cali_handle_t handle) { return delete_calibration(1, handle); }
#endif
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
esp_err_t adc_cali_create_scheme_line_fitting(const adc_cali_line_fitting_config_t* config, adc_cali_handle_t* output) {
    state.last_cali_atten = config->atten; state.last_cali_width = config->bitwidth;
#if CONFIG_IDF_TARGET_ESP32
    state.last_vref = config->default_vref;
#endif
    return create_calibration(2, config->unit_id, output);
}
esp_err_t adc_cali_delete_scheme_line_fitting(adc_cali_handle_t handle) { return delete_calibration(2, handle); }
#endif
#if SOC_DAC_SUPPORTED
esp_err_t dac_oneshot_new_channel(const dac_oneshot_config_t* config, dac_oneshot_handle_t* output) {
    ++state.new_dac_calls;
    if (state.new_dac != ESP_OK) return state.new_dac;
    auto& dac = fake::dacs[static_cast<unsigned>(config->chan_id)];
    if (dac.live) return ESP_ERR_INVALID_STATE;
    dac.live = true; dac.channel = config->chan_id; ++state.live_dac; *output = &dac; return ESP_OK;
}
esp_err_t dac_oneshot_output_voltage(dac_oneshot_handle_t handle, std::uint8_t value) {
    if (!handle || !handle->live) std::abort();
    ++state.output_dac_calls; state.last_dac = value; return state.output_dac;
}
esp_err_t dac_oneshot_del_channel(dac_oneshot_handle_t handle) {
    if (!handle || !handle->live) std::abort();
    ++state.delete_dac_calls;
    if (state.delete_dac != ESP_OK) return state.delete_dac;
    handle->live = false; --state.live_dac; return ESP_OK;
}
#endif

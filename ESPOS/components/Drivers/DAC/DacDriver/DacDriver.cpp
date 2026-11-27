#include "DacDriver.h"

namespace espos::drivers {
DacDriver::~DacDriver() { (void)close(); }
esp_err_t DacDriver::open(const Config& config)
{
#if SOC_DAC_SUPPORTED
    if (handle_) return ESP_ERR_INVALID_STATE;
    if (config.channel < 0 || config.channel >= SOC_DAC_CHAN_NUM ||
        config.initial_value < 0 || config.initial_value > 255) return ESP_ERR_INVALID_ARG;
    dac_oneshot_config_t sdk{};
    sdk.chan_id = static_cast<dac_channel_t>(config.channel);
    dac_oneshot_handle_t handle = nullptr;
    auto result = dac_oneshot_new_channel(&sdk, &handle);
    if (result != ESP_OK) return result;
    handle_ = handle;
    closing_ = false;
    result = dac_oneshot_output_voltage(handle_, static_cast<uint8_t>(config.initial_value));
    if (result != ESP_OK) {
        const auto cleanup = close();
        if (cleanup != ESP_OK) return cleanup;
    }
    return result;
#else
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t DacDriver::write(int value)
{
#if SOC_DAC_SUPPORTED
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    if (value < 0 || value > 255) return ESP_ERR_INVALID_ARG;
    return dac_oneshot_output_voltage(handle_, static_cast<uint8_t>(value));
#else
    (void)value;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t DacDriver::close()
{
#if SOC_DAC_SUPPORTED
    if (!handle_) return ESP_OK;
    closing_ = true;
    const auto result = dac_oneshot_del_channel(handle_);
    if (result == ESP_OK) { handle_ = nullptr; closing_ = false; }
    return result;
#else
    return ESP_OK;
#endif
}
} // namespace espos::drivers

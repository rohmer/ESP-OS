#include "AdcDriver.h"

namespace espos::drivers {
AdcDriver::~AdcDriver() { (void)close(); }

bool AdcDriver::valid_channel(adc_channel_t channel) const noexcept
{
#if SOC_ADC_SUPPORTED
    const auto index = static_cast<int>(channel);
    return index >= 0 && index < SOC_ADC_CHANNEL_NUM(static_cast<int>(config_.unit))
        && static_cast<std::size_t>(index) < channels_.size();
#else
    (void)channel;
    return false;
#endif
}

esp_err_t AdcDriver::open(const Config& config)
{
#if SOC_ADC_SUPPORTED
    if (handle_) return ESP_ERR_INVALID_STATE;
    const auto unit = static_cast<int>(config.unit);
    if (unit < 0 || unit >= SOC_ADC_PERIPH_NUM) return ESP_ERR_INVALID_ARG;
    adc_oneshot_unit_init_cfg_t sdk{};
    sdk.unit_id = config.unit;
    sdk.clk_src = config.clock_source;
    sdk.ulp_mode = config.ulp_mode;
    adc_oneshot_unit_handle_t handle = nullptr;
    const auto result = adc_oneshot_new_unit(&sdk, &handle);
    if (result == ESP_OK) {
        handle_ = handle;
        config_ = config;
        closing_ = false;
    }
    return result;
#else
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t AdcDriver::create_calibration(adc_channel_t channel, const ChannelConfig& config, Channel& state)
{
#if SOC_ADC_SUPPORTED
    (void)channel;
    (void)config;
    (void)state;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t curve{};
    curve.unit_id = config_.unit;
    curve.chan = channel;
    curve.atten = config.attenuation;
    curve.bitwidth = config.bitwidth;
    const auto curve_result = adc_cali_create_scheme_curve_fitting(&curve, &state.calibration);
    if (curve_result == ESP_OK) { state.scheme = Scheme::curve; return ESP_OK; }
    if (curve_result != ESP_ERR_NOT_SUPPORTED) return curve_result;
#endif
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t line{};
    line.unit_id = config_.unit;
    line.atten = config.attenuation;
    line.bitwidth = config.bitwidth;
#if CONFIG_IDF_TARGET_ESP32
    line.default_vref = config.default_vref_mv;
#endif
    const auto line_result = adc_cali_create_scheme_line_fitting(&line, &state.calibration);
    if (line_result == ESP_OK) state.scheme = Scheme::line;
    return line_result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
#else
    (void)channel; (void)config; (void)state;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t AdcDriver::delete_calibration(Channel& channel)
{
    if (!channel.calibration) return ESP_OK;
    esp_err_t result = ESP_ERR_NOT_SUPPORTED;
#if SOC_ADC_SUPPORTED && ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    if (channel.scheme == Scheme::curve) result = adc_cali_delete_scheme_curve_fitting(channel.calibration);
#endif
#if SOC_ADC_SUPPORTED && ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    if (channel.scheme == Scheme::line) result = adc_cali_delete_scheme_line_fitting(channel.calibration);
#endif
    if (result == ESP_OK) { channel.calibration = nullptr; channel.scheme = Scheme::none; }
    return result;
}

esp_err_t AdcDriver::configure_channel(adc_channel_t channel, const ChannelConfig& config)
{
#if SOC_ADC_SUPPORTED
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    if (!valid_channel(channel)) return ESP_ERR_INVALID_ARG;
    const auto attenuation = static_cast<int>(config.attenuation);
    const auto width = static_cast<int>(config.bitwidth);
#if defined(SOC_ADC_RTC_MIN_BITWIDTH) && defined(SOC_ADC_RTC_MAX_BITWIDTH)
    constexpr int minimum_width = SOC_ADC_RTC_MIN_BITWIDTH;
    constexpr int maximum_width = SOC_ADC_RTC_MAX_BITWIDTH;
#else
    // Compatibility with SDK surfaces without the SoC width constants. The
    // SDK still performs target-specific validation before changing hardware.
    constexpr int minimum_width = 9;
    constexpr int maximum_width = 32;
#endif
    if (attenuation < 0 || attenuation > static_cast<int>(ADC_ATTEN_DB_12) ||
        (width != 0 && (width < minimum_width || width > maximum_width)) ||
        (config.calibration != Calibration::disabled && config.calibration != Calibration::optional &&
         config.calibration != Calibration::required)) return ESP_ERR_INVALID_ARG;
    auto& state = channels_[static_cast<std::size_t>(channel)];
    if (state.configured || state.calibration) return ESP_ERR_INVALID_STATE;

    if (config.calibration != Calibration::disabled) {
        const auto result = create_calibration(channel, config, state);
        if (result != ESP_OK && (result != ESP_ERR_NOT_SUPPORTED || config.calibration == Calibration::required))
            return result;
    }
    adc_oneshot_chan_cfg_t sdk{};
    sdk.atten = config.attenuation;
    sdk.bitwidth = config.bitwidth;
    const auto result = adc_oneshot_config_channel(handle_, channel, &sdk);
    if (result != ESP_OK) {
        const auto cleanup = delete_calibration(state);
        // Retain a failed calibration cleanup for close(); prevent reconfiguration.
        if (cleanup != ESP_OK) closing_ = true;
        return result;
    }
    state.configured = true;
    return ESP_OK;
#else
    (void)channel; (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t AdcDriver::configure_gpio(int gpio, const ChannelConfig& config, adc_channel_t* channel_out)
{
#if SOC_ADC_SUPPORTED
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    adc_unit_t unit{}; adc_channel_t channel{};
    const auto result = adc_oneshot_io_to_channel(gpio, &unit, &channel);
    if (result != ESP_OK) return result;
    if (unit != config_.unit) return ESP_ERR_INVALID_ARG;
    const auto configured = configure_channel(channel, config);
    if (configured == ESP_OK && channel_out) *channel_out = channel;
    return configured;
#else
    (void)gpio; (void)config; (void)channel_out;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

bool AdcDriver::channel_configured(adc_channel_t channel) const noexcept
{
    return is_open() && valid_channel(channel) && channels_[static_cast<std::size_t>(channel)].configured;
}
bool AdcDriver::channel_calibrated(adc_channel_t channel) const noexcept
{
    return channel_configured(channel) && channels_[static_cast<std::size_t>(channel)].calibration != nullptr;
}
esp_err_t AdcDriver::read_raw(adc_channel_t channel, int& raw)
{
#if SOC_ADC_SUPPORTED
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    if (!valid_channel(channel)) return ESP_ERR_INVALID_ARG;
    if (!channel_configured(channel)) return ESP_ERR_INVALID_STATE;
    int value = 0;
    const auto result = adc_oneshot_read(handle_, channel, &value);
    if (result == ESP_OK) raw = value;
    return result;
#else
    (void)channel; (void)raw;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t AdcDriver::read_millivolts(adc_channel_t channel, int& millivolts)
{
#if SOC_ADC_SUPPORTED
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    if (!valid_channel(channel)) return ESP_ERR_INVALID_ARG;
    if (!channel_configured(channel)) return ESP_ERR_INVALID_STATE;
    const auto calibration = channels_[static_cast<std::size_t>(channel)].calibration;
    if (!calibration) return ESP_ERR_NOT_SUPPORTED;
    int raw = 0, value = 0;
    auto result = adc_oneshot_read(handle_, channel, &raw);
    if (result == ESP_OK) result = adc_cali_raw_to_voltage(calibration, raw, &value);
    if (result == ESP_OK) millivolts = value;
    return result;
#else
    (void)channel; (void)millivolts;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t AdcDriver::close()
{
#if SOC_ADC_SUPPORTED
    if (!handle_) return ESP_OK;
    closing_ = true;
    esp_err_t result = ESP_OK;
    for (auto& channel : channels_) {
        const auto cleanup = delete_calibration(channel);
        if (result == ESP_OK && cleanup != ESP_OK) result = cleanup;
    }
    if (result != ESP_OK) return result;
    result = adc_oneshot_del_unit(handle_);
    if (result == ESP_OK) {
        handle_ = nullptr;
        channels_ = {};
        closing_ = false;
    }
    return result;
#else
    return ESP_OK;
#endif
}
} // namespace espos::drivers

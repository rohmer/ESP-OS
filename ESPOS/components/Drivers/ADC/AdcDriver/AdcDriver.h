#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
#include "soc/soc_caps.h"
#include "esp_adc/adc_oneshot.h"

namespace espos::drivers {

/// Owns one ESP-IDF ADC oneshot unit. Call from one task at a time, not an ISR.
/// Channel/calibration bookkeeping is fixed storage; SDK handles use SDK release APIs.
class AdcDriver final {
public:
    enum class Calibration : std::uint8_t { disabled, optional, required };
    struct Config {
        adc_unit_t unit = ADC_UNIT_1;
        adc_oneshot_clk_src_t clock_source{};
        adc_ulp_mode_t ulp_mode = ADC_ULP_MODE_DISABLE;
    };
    struct ChannelConfig {
        adc_atten_t attenuation = ADC_ATTEN_DB_12;
        adc_bitwidth_t bitwidth = ADC_BITWIDTH_DEFAULT;
        Calibration calibration = Calibration::disabled;
        /// ESP32 line-fitting fallback reference. Zero asks the SDK to use eFuse data.
        std::uint32_t default_vref_mv = 0;
    };

    AdcDriver() = default;
    ~AdcDriver();
    AdcDriver(const AdcDriver&) = delete;
    AdcDriver& operator=(const AdcDriver&) = delete;
    AdcDriver(AdcDriver&&) = delete;
    AdcDriver& operator=(AdcDriver&&) = delete;

    static constexpr bool supported() noexcept {
#if SOC_ADC_SUPPORTED
        return true;
#else
        return false;
#endif
    }
    esp_err_t open(const Config& config);
    esp_err_t open() { return open(Config{}); }
    /// Configure each channel once per open(). Close/reopen to change it.
    /// Optional calibration falls back to raw readings only on ESP_ERR_NOT_SUPPORTED.
    esp_err_t configure_channel(adc_channel_t channel, const ChannelConfig& config);
    esp_err_t configure_channel(adc_channel_t channel) { return configure_channel(channel, ChannelConfig{}); }
    /// Resolve GPIO through the SDK and require it to belong to this ADC unit.
    /// channel_out is written only on success and can be null.
    esp_err_t configure_gpio(int gpio, const ChannelConfig& config, adc_channel_t* channel_out = nullptr);
    esp_err_t read_raw(adc_channel_t channel, int& raw);
    /// Requires a calibration handle; never estimates voltage from raw codes.
    esp_err_t read_millivolts(adc_channel_t channel, int& millivolts);
    bool channel_configured(adc_channel_t channel) const noexcept;
    bool channel_calibrated(adc_channel_t channel) const noexcept;
    /// Idempotent. On SDK cleanup failure retain handles for a later close() retry.
    /// A partially closed instance rejects all operations except close().
    esp_err_t close();
    bool is_open() const noexcept { return handle_ != nullptr && !closing_; }
    adc_oneshot_unit_handle_t native_handle() const noexcept { return handle_; }

private:
#if SOC_ADC_SUPPORTED
    static constexpr std::size_t channel_capacity = SOC_ADC_MAX_CHANNEL_NUM;
#else
    static constexpr std::size_t channel_capacity = 1;
#endif
    enum class Scheme : std::uint8_t { none, curve, line };
    struct Channel {
        adc_cali_handle_t calibration = nullptr;
        Scheme scheme = Scheme::none;
        bool configured = false;
    };
    static esp_err_t delete_calibration(Channel& channel);
    esp_err_t create_calibration(adc_channel_t channel, const ChannelConfig& config, Channel& state);
    bool valid_channel(adc_channel_t channel) const noexcept;

    adc_oneshot_unit_handle_t handle_ = nullptr;
    Config config_{};
    std::array<Channel, channel_capacity> channels_{};
    bool closing_ = false;
};
} // namespace espos::drivers

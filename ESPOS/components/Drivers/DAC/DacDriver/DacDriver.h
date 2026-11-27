#pragma once

#include "esp_err.h"
#include "soc/soc_caps.h"
#if SOC_DAC_SUPPORTED
#include "driver/dac_oneshot.h"
#endif

namespace espos::drivers {
/// Owns one native eight-bit DAC channel. Calls must be serialized in task context.
/// On targets without a DAC every operation except close() reports NOT_SUPPORTED.
class DacDriver final {
public:
    struct Config {
        int channel = 0;       ///< Zero-based SDK DAC channel; GPIO routing is fixed by hardware.
        int initial_value = 0; ///< 0..255, applied before open() succeeds.
    };
#if SOC_DAC_SUPPORTED
    using NativeHandle = dac_oneshot_handle_t;
#else
    using NativeHandle = void*;
#endif
    DacDriver() = default;
    ~DacDriver();
    DacDriver(const DacDriver&) = delete;
    DacDriver& operator=(const DacDriver&) = delete;
    DacDriver(DacDriver&&) = delete;
    DacDriver& operator=(DacDriver&&) = delete;

    static constexpr bool supported() noexcept {
#if SOC_DAC_SUPPORTED
        return true;
#else
        return false;
#endif
    }
    esp_err_t open(const Config& config);
    esp_err_t open() { return open(Config{}); }
    /// An integer parameter rejects out-of-range values rather than truncating them.
    esp_err_t write(int value);
    /// Idempotent; retains a failed cleanup handle for a subsequent close() retry.
    esp_err_t close();
    bool is_open() const noexcept { return handle_ != nullptr && !closing_; }
    NativeHandle native_handle() const noexcept { return handle_; }

private:
    NativeHandle handle_ = nullptr;
    bool closing_ = false;
};
} // namespace espos::drivers

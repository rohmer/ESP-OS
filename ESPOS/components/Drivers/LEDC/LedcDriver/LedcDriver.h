#pragma once

#include <cstdint>
#include "soc/soc_caps.h"
#include "driver/gpio.h"
#include "driver/ledc.h"

namespace espos::drivers {

/** Exclusively owns one LEDC timer, channel and output pin.
 * Task context only; externally serialize operations on the same instance.
 * Separate instances reserve resources atomically without heap allocation.
 * Do not access these resources directly through ESP-IDF while open.
 */
class LedcDriver final {
public:
    struct Config {
        gpio_num_t pin = GPIO_NUM_NC;
        ledc_mode_t speed_mode = LEDC_LOW_SPEED_MODE;
        ledc_timer_t timer = LEDC_TIMER_0;
        ledc_channel_t channel = LEDC_CHANNEL_0;
        std::uint32_t frequency_hz = 5'000;
        unsigned resolution_bits = 10;
        std::uint32_t initial_duty = 0;
        std::uint32_t hpoint = 0;
        bool output_invert = false;
#if SOC_LEDC_SUPPORTED
        // AUTO resolves to a fixed target-supported clock, not SDK per-timer
        // guessing. All open wrappers must use the same explicit clock.
        ledc_clk_cfg_t clock = LEDC_AUTO_CLK;
#else
        ledc_clk_cfg_t clock{};
#endif
    };

    LedcDriver() noexcept = default;
    ~LedcDriver() noexcept;
    LedcDriver(const LedcDriver&) = delete;
    LedcDriver& operator=(const LedcDriver&) = delete;
    LedcDriver(LedcDriver&&) = delete;
    LedcDriver& operator=(LedcDriver&&) = delete;

    static constexpr bool supported() noexcept {
#if SOC_LEDC_SUPPORTED
        return true;
#else
        return false;
#endif
    }
    esp_err_t open(const Config& config);
    // Stops/deconfigures channel, resets GPIO, pauses/deconfigures timer.
    // Failed cleanup retains reservations for close() retry. Destructor aborts
    // if resources remain live: explicitly close() to recover from SDK errors.
    esp_err_t close();
    // Absolute counter ticks; range 0..max_duty(). Resumes a stopped channel.
    esp_err_t set_duty(std::uint32_t duty, std::uint32_t hpoint = 0);
    esp_err_t get_duty(std::uint32_t& duty) const;
    esp_err_t set_inverted(bool inverted);
    // idle_high is the LEDC signal level before output inversion.
    esp_err_t stop(bool idle_high = false);
    // Changes this exclusively owned timer; actual divider frequency can round.
    esp_err_t set_frequency(std::uint32_t frequency_hz);
    esp_err_t get_frequency(std::uint32_t& frequency_hz) const;

    bool is_open() const noexcept { return reserved_; }
    bool needs_recovery() const noexcept { return recovery_; }
    bool is_running() const noexcept { return reserved_ && !recovery_ && running_; }
    // Conservative 2^bits-1 ceiling avoids the full-duty overflow on several
    // ESP32 revisions at maximum resolution.
    std::uint32_t max_duty() const noexcept;

private:
    esp_err_t configure_channel();
    Config config_{};
    std::uint32_t duty_ = 0;
    bool reserved_ = false;
    bool timer_attempted_ = false;
    bool timer_configured_ = false;
    bool timer_paused_ = false;
    bool channel_attempted_ = false;
    bool channel_stopped_ = false;
    bool pin_reset_ = false;
    bool running_ = false;
    bool recovery_ = false;
};

} // namespace espos::drivers

#include "LedcDriver.h"
#include "GPIO/GpioDriver/PinOwnership.h"

#include <climits>
#include <cstdlib>

#if SOC_LEDC_SUPPORTED
#include "freertos/FreeRTOS.h"

namespace {
portMUX_TYPE resource_lock = portMUX_INITIALIZER_UNLOCKED;
const void* timer_owners[LEDC_SPEED_MODE_MAX][SOC_LEDC_TIMER_NUM]{};
const void* channel_owners[LEDC_SPEED_MODE_MAX][SOC_LEDC_CHANNEL_NUM]{};
unsigned active_owners = 0;
ledc_clk_cfg_t common_clock = LEDC_AUTO_CLK;

ledc_clk_cfg_t default_clock()
{
#if SOC_LEDC_SUPPORT_XTAL_CLOCK
    return LEDC_USE_XTAL_CLK;
#elif SOC_LEDC_SUPPORT_APB_CLOCK
    return LEDC_USE_APB_CLK;
#elif SOC_LEDC_SUPPORT_PLL_DIV_CLOCK
    return LEDC_USE_PLL_DIV_CLK;
#else
    return LEDC_USE_RC_FAST_CLK;
#endif
}

bool valid_clock(ledc_clk_cfg_t clock, ledc_mode_t mode)
{
    if (clock == LEDC_USE_RC_FAST_CLK) return mode == LEDC_LOW_SPEED_MODE;
#if SOC_LEDC_SUPPORT_XTAL_CLOCK
    if (clock == LEDC_USE_XTAL_CLK) return true;
#endif
#if SOC_LEDC_SUPPORT_APB_CLOCK
    if (clock == LEDC_USE_APB_CLK) return true;
#endif
#if SOC_LEDC_SUPPORT_PLL_DIV_CLOCK
    if (clock == LEDC_USE_PLL_DIV_CLK) return true;
#endif
#if SOC_LEDC_SUPPORT_REF_TICK
    if (clock == LEDC_USE_REF_TICK) return true;
#endif
    return false;
}

bool reserve_resources(const espos::drivers::LedcDriver::Config& config, const void* owner)
{
    bool acquired = false;
    portENTER_CRITICAL(&resource_lock);
    if (!timer_owners[config.speed_mode][config.timer] &&
        !channel_owners[config.speed_mode][config.channel] &&
        (!active_owners || common_clock == config.clock)) {
        timer_owners[config.speed_mode][config.timer] = owner;
        channel_owners[config.speed_mode][config.channel] = owner;
        common_clock = config.clock;
        ++active_owners;
        acquired = true;
    }
    portEXIT_CRITICAL(&resource_lock);
    return acquired;
}

void release_resources(const espos::drivers::LedcDriver::Config& config)
{
    portENTER_CRITICAL(&resource_lock);
    timer_owners[config.speed_mode][config.timer] = nullptr;
    channel_owners[config.speed_mode][config.channel] = nullptr;
    if (--active_owners == 0) common_clock = LEDC_AUTO_CLK;
    portEXIT_CRITICAL(&resource_lock);
}
} // namespace
#endif

namespace espos::drivers {
LedcDriver::~LedcDriver() noexcept
{
    if (close() != ESP_OK && is_open()) std::abort();
}

std::uint32_t LedcDriver::max_duty() const noexcept
{
    return reserved_ ? (std::uint32_t{1} << config_.resolution_bits) - 1U : 0U;
}

esp_err_t LedcDriver::open(const Config& requested)
{
#if SOC_LEDC_SUPPORTED
    if (is_open()) return ESP_ERR_INVALID_STATE;
    Config config = requested;
    if (config.clock == LEDC_AUTO_CLK) config.clock = default_clock();
    if (!GPIO_IS_VALID_OUTPUT_GPIO(config.pin) ||
        static_cast<int>(config.speed_mode) < 0 || config.speed_mode >= LEDC_SPEED_MODE_MAX ||
        static_cast<int>(config.timer) < 0 || static_cast<unsigned>(config.timer) >= SOC_LEDC_TIMER_NUM ||
        static_cast<int>(config.channel) < 0 || static_cast<unsigned>(config.channel) >= SOC_LEDC_CHANNEL_NUM ||
        !config.frequency_hz || config.frequency_hz > INT_MAX || !config.resolution_bits ||
        config.resolution_bits > SOC_LEDC_TIMER_BIT_WIDTH || config.resolution_bits >= 32 ||
        !valid_clock(config.clock, config.speed_mode)) return ESP_ERR_INVALID_ARG;
    const std::uint32_t maximum = (std::uint32_t{1} << config.resolution_bits) - 1U;
    if (config.initial_duty > maximum || config.hpoint > maximum) return ESP_ERR_INVALID_ARG;
    if (!detail::reserve_gpio(config.pin, this)) return ESP_ERR_INVALID_STATE;
    if (!reserve_resources(config, this)) {
        detail::release_gpio(config.pin, this);
        return ESP_ERR_INVALID_STATE;
    }
    config_ = config;
    duty_ = config.initial_duty;
    reserved_ = recovery_ = timer_attempted_ = true;
    ledc_timer_config_t timer{};
    timer.speed_mode = config.speed_mode;
    timer.timer_num = config.timer;
    timer.duty_resolution = static_cast<ledc_timer_bit_t>(config.resolution_bits);
    timer.freq_hz = config.frequency_hz;
    timer.clk_cfg = config.clock;
    auto result = ledc_timer_config(&timer);
    if (result == ESP_OK) {
        timer_configured_ = true;
        channel_attempted_ = true;
        result = configure_channel();
    }
    if (result == ESP_OK) { recovery_ = false; running_ = true; }
    else (void)close();
    return result;
#else
    (void)requested;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::configure_channel()
{
#if SOC_LEDC_SUPPORTED
    ledc_channel_config_t native{};
    native.gpio_num = config_.pin;
    native.speed_mode = config_.speed_mode;
    native.channel = config_.channel;
    native.timer_sel = config_.timer;
    native.duty = duty_;
    native.hpoint = static_cast<int>(config_.hpoint);
    native.flags.output_invert = config_.output_invert;
    return ledc_channel_config(&native);
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::close()
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_) return ESP_OK;
    recovery_ = true;
    if (channel_attempted_) {
        if (!channel_stopped_) {
            const auto result = ledc_stop(config_.speed_mode, config_.channel, 0);
            if (result != ESP_OK) return result;
            channel_stopped_ = true;
            running_ = false;
        }
        ledc_channel_config_t channel{};
        channel.speed_mode = config_.speed_mode;
        channel.channel = config_.channel;
        channel.deconfigure = true;
        const auto result = ledc_channel_config(&channel);
        if (result != ESP_OK) return result;
        channel_attempted_ = false;
    }
    if (!pin_reset_) {
        const auto result = gpio_reset_pin(config_.pin);
        if (result != ESP_OK) return result;
        pin_reset_ = true;
    }
    if (timer_attempted_) {
        if (!timer_paused_) {
            const auto result = ledc_timer_pause(config_.speed_mode, config_.timer);
            // A failed initial timer_config can leave no group context at all.
            if (result != ESP_OK && !(result == ESP_ERR_INVALID_STATE && !timer_configured_))
                return result;
            timer_paused_ = true;
        }
        ledc_timer_config_t timer{};
        timer.speed_mode = config_.speed_mode;
        timer.timer_num = config_.timer;
        timer.deconfigure = true;
        const auto result = ledc_timer_config(&timer);
        // A failed initial configuration can also leave a group context but
        // never acquire a timer clock. INVALID_STATE means already absent here.
        if (result != ESP_OK && !(result == ESP_ERR_INVALID_STATE && !timer_configured_))
            return result;
        timer_attempted_ = timer_configured_ = false;
    }
    release_resources(config_);
    detail::release_gpio(config_.pin, this);
    config_ = {};
    reserved_ = recovery_ = timer_paused_ = channel_stopped_ = pin_reset_ = false;
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

esp_err_t LedcDriver::set_duty(std::uint32_t duty, std::uint32_t hpoint)
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    if (duty > max_duty() || hpoint > max_duty()) return ESP_ERR_INVALID_ARG;
    const auto result = ledc_set_duty_and_update(config_.speed_mode, config_.channel, duty, hpoint);
    if (result == ESP_OK) { duty_ = duty; config_.hpoint = hpoint; running_ = true; }
    else recovery_ = true;
    return result;
#else
    (void)duty; (void)hpoint;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::get_duty(std::uint32_t& duty) const
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    const auto value = ledc_get_duty(config_.speed_mode, config_.channel);
    if (value == LEDC_ERR_DUTY) return ESP_FAIL;
    duty = value;
    return ESP_OK;
#else
    (void)duty;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::set_inverted(bool inverted)
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    const bool stopped = !running_;
    // Reconfiguration starts the signal. Require a running channel so an
    // inversion change cannot unexpectedly re-enable a deliberately idle pin.
    if (stopped) return ESP_ERR_INVALID_STATE;
    config_.output_invert = inverted;
    const auto result = configure_channel();
    if (result != ESP_OK) recovery_ = true;
    return result;
#else
    (void)inverted;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::stop(bool idle_high)
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    const auto result = ledc_stop(config_.speed_mode, config_.channel, idle_high ? 1U : 0U);
    if (result == ESP_OK) running_ = false;
    else recovery_ = true;
    return result;
#else
    (void)idle_high;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::set_frequency(std::uint32_t frequency_hz)
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    if (!frequency_hz || frequency_hz > INT_MAX) return ESP_ERR_INVALID_ARG;
    const auto result = ledc_set_freq(config_.speed_mode, config_.timer, frequency_hz);
    if (result == ESP_OK) config_.frequency_hz = frequency_hz;
    else recovery_ = true;
    return result;
#else
    (void)frequency_hz;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t LedcDriver::get_frequency(std::uint32_t& frequency_hz) const
{
#if SOC_LEDC_SUPPORTED
    if (!reserved_ || recovery_) return ESP_ERR_INVALID_STATE;
    const auto value = ledc_get_freq(config_.speed_mode, config_.timer);
    if (!value) return ESP_FAIL;
    frequency_hz = value;
    return ESP_OK;
#else
    (void)frequency_hz;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
} // namespace espos::drivers

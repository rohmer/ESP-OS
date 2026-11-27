#include "GpTimerDriver.h"

#include <cstdlib>

namespace espos::drivers {

GpTimerDriver::~GpTimerDriver() noexcept
{
    // Returning with a live SDK timer could leave its ISR using an expired
    // application callback/context. Explicit close() allows error recovery;
    // destruction must not silently continue when that recovery is unresolved.
    if (close() != ESP_OK && is_open()) std::abort();
}

esp_err_t GpTimerDriver::open(const Config& config)
{
#if SOC_GPTIMER_SUPPORTED
    if (is_open()) return ESP_ERR_INVALID_STATE;
    if (!config.resolution_hz || config.interrupt_priority < 0 || config.interrupt_priority > 3 ||
        (config.direction != GPTIMER_COUNT_UP && config.direction != GPTIMER_COUNT_DOWN))
        return ESP_ERR_INVALID_ARG;
    gptimer_config_t native{};
    native.clk_src = config.clock_source;
    native.direction = config.direction;
    native.resolution_hz = config.resolution_hz;
    native.intr_priority = config.interrupt_priority;
    native.flags.intr_shared = config.shared_interrupt;
    native.flags.allow_pd = config.allow_power_down;
    gptimer_handle_t created = nullptr;
    const auto result = gptimer_new_timer(&native, &created);
    if (result != ESP_OK) return result;
    handle_ = created;
    state_ = State::Initialized;
    return ESP_OK;
#else
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::close()
{
#if SOC_GPTIMER_SUPPORTED
    if (!is_open()) return ESP_OK;
    const bool recovering = needs_recovery();
    if (state_ == State::Running || recovering) {
        const auto result = gptimer_stop(handle_);
        if (result != ESP_OK && !(recovering && result == ESP_ERR_INVALID_STATE)) {
            state_ = State::RecoveryRequired;
            return result;
        }
        state_ = recovering ? State::RecoveryRequired : State::Enabled;
    }
    if (state_ == State::Enabled || recovering) {
        const auto result = gptimer_disable(handle_);
        if (result != ESP_OK && !(recovering && result == ESP_ERR_INVALID_STATE)) {
            state_ = State::RecoveryRequired;
            return result;
        }
        state_ = State::Initialized;
    }
    const auto result = gptimer_del_timer(handle_);
    if (result == ESP_OK) {
        handle_ = nullptr;
        state_ = State::Closed;
    } else {
        state_ = State::RecoveryRequired;
    }
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::enable()
{
#if SOC_GPTIMER_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    const auto result = gptimer_enable(handle_);
    state_ = result == ESP_OK ? State::Enabled : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::disable()
{
#if SOC_GPTIMER_SUPPORTED
    if (state_ != State::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = gptimer_disable(handle_);
    state_ = result == ESP_OK ? State::Initialized : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::start()
{
#if SOC_GPTIMER_SUPPORTED
    if (state_ != State::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = gptimer_start(handle_);
    state_ = result == ESP_OK ? State::Running : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::stop()
{
#if SOC_GPTIMER_SUPPORTED
    if (state_ != State::Running) return ESP_ERR_INVALID_STATE;
    const auto result = gptimer_stop(handle_);
    state_ = result == ESP_OK ? State::Enabled : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::register_alarm_callback(gptimer_alarm_cb_t callback, void* context)
{
#if SOC_GPTIMER_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    const gptimer_event_callbacks_t callbacks{callback};
    return gptimer_register_event_callbacks(handle_, &callbacks, context);
#else
    (void)callback;
    (void)context;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::set_alarm(const Alarm& alarm)
{
#if SOC_GPTIMER_SUPPORTED
    if (!usable()) return ESP_ERR_INVALID_STATE;
    if (alarm.auto_reload && alarm.alarm_count == alarm.reload_count) return ESP_ERR_INVALID_ARG;
    gptimer_alarm_config_t native{};
    native.alarm_count = alarm.alarm_count;
    native.reload_count = alarm.reload_count;
    native.flags.auto_reload_on_alarm = alarm.auto_reload;
    return gptimer_set_alarm_action(handle_, &native);
#else
    (void)alarm;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::clear_alarm()
{
#if SOC_GPTIMER_SUPPORTED
    return usable() ? gptimer_set_alarm_action(handle_, nullptr) : ESP_ERR_INVALID_STATE;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::set_raw_count(std::uint64_t count)
{
#if SOC_GPTIMER_SUPPORTED
    return usable() ? gptimer_set_raw_count(handle_, count) : ESP_ERR_INVALID_STATE;
#else
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::get_raw_count(std::uint64_t& count) const
{
#if SOC_GPTIMER_SUPPORTED
    return usable() ? gptimer_get_raw_count(handle_, &count) : ESP_ERR_INVALID_STATE;
#else
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::get_captured_count(std::uint64_t& count) const
{
#if SOC_GPTIMER_SUPPORTED
    return usable() ? gptimer_get_captured_count(handle_, &count) : ESP_ERR_INVALID_STATE;
#else
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t GpTimerDriver::get_resolution(std::uint32_t& resolution_hz) const
{
#if SOC_GPTIMER_SUPPORTED
    return usable() ? gptimer_get_resolution(handle_, &resolution_hz) : ESP_ERR_INVALID_STATE;
#else
    (void)resolution_hz;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

} // namespace espos::drivers

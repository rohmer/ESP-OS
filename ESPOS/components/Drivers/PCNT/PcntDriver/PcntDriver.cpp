#include "PcntDriver.h"

#include <cstdlib>

#if SOC_PCNT_SUPPORTED
#include "esp_attr.h"
#endif

namespace espos::drivers {

#if SOC_PCNT_SUPPORTED
namespace {
bool IRAM_ATTR preserve_accumulation(pcnt_unit_handle_t, const pcnt_watch_event_data_t*, void*) {
    return false;
}
bool valid_edge(pcnt_channel_edge_action_t action) {
    return action == PCNT_CHANNEL_EDGE_ACTION_HOLD || action == PCNT_CHANNEL_EDGE_ACTION_INCREASE ||
           action == PCNT_CHANNEL_EDGE_ACTION_DECREASE;
}
bool valid_level(pcnt_channel_level_action_t action) {
    return action == PCNT_CHANNEL_LEVEL_ACTION_KEEP || action == PCNT_CHANNEL_LEVEL_ACTION_INVERSE ||
           action == PCNT_CHANNEL_LEVEL_ACTION_HOLD;
}
} // namespace
#endif

PcntDriver::~PcntDriver() noexcept {
    if (close() != ESP_OK && is_open()) std::abort();
}

std::size_t PcntDriver::channel_count() const noexcept {
    std::size_t count = 0;
    for (const auto channel : channels_) if (channel) ++count;
    return count;
}

std::size_t PcntDriver::watch_point_count() const noexcept {
    std::size_t count = 0;
    for (const auto& point : watch_points_) if (point.used) ++count;
    return count;
}

esp_err_t PcntDriver::open(const Config& config) {
#if SOC_PCNT_SUPPORTED
    if (is_open()) return ESP_ERR_INVALID_STATE;
    if (config.low_limit >= 0 || config.high_limit <= 0 || config.group_id < 0 ||
        config.interrupt_priority < 0 || config.interrupt_priority > 3) return ESP_ERR_INVALID_ARG;
    pcnt_unit_config_t native{};
    native.low_limit = config.low_limit;
    native.high_limit = config.high_limit;
    native.group_id = config.group_id;
    native.clk_src = config.clock_source;
    native.intr_priority = config.interrupt_priority;
    native.flags.accum_count = config.accumulate_count;
    pcnt_unit_handle_t created = nullptr;
    auto result = pcnt_new_unit(&native, &created);
    if (result != ESP_OK) return result;
    handle_ = created;
    state_ = State::Initialized;
    low_limit_ = config.low_limit;
    high_limit_ = config.high_limit;
    accumulate_ = config.accumulate_count;
    enable_attempted_ = false;
    if (accumulate_) {
        result = add_watch_point(low_limit_);
        if (result == ESP_OK) result = add_watch_point(high_limit_);
        if (result == ESP_OK) result = clear_count();
        if (result != ESP_OK) {
            // Roll back all successful steps, retaining ownership if SDK cleanup
            // itself fails. The original setup error remains the return value.
            (void)close();
            return result;
        }
    }
    return ESP_OK;
#else
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::close() {
#if SOC_PCNT_SUPPORTED
    if (!is_open()) return ESP_OK;
    if (is_quarantined()) return quarantine_error_;
    const bool recovering = needs_recovery();
    if (state_ == State::Running || recovering) {
        const auto result = pcnt_unit_stop(handle_);
        if (result != ESP_OK && !(recovering && result == ESP_ERR_INVALID_STATE)) {
            state_ = State::RecoveryRequired;
            return result;
        }
        state_ = recovering ? State::RecoveryRequired : State::Enabled;
    }
    if (state_ == State::Enabled || recovering) {
        const auto result = pcnt_unit_disable(handle_);
        if (result != ESP_OK && !(recovering && result == ESP_ERR_INVALID_STATE)) {
            state_ = State::RecoveryRequired;
            return result;
        }
        state_ = State::Initialized;
    }
    for (auto& channel : channels_) {
        if (!channel) continue;
        const auto result = pcnt_del_channel(channel);
        if (result != ESP_OK) { state_ = State::RecoveryRequired; return result; }
        channel = nullptr;
    }
    for (auto& point : watch_points_) {
        if (!point.used) continue;
        const auto result = pcnt_unit_remove_watch_point(handle_, point.value);
        if (result != ESP_OK) { state_ = State::RecoveryRequired; return result; }
        point.used = false;
    }
    const auto result = pcnt_del_unit(handle_);
    if (result != ESP_OK) {
        // ESP-IDF 6.1 pcnt_del_unit disables the selected source clock before
        // pcnt_destroy frees its IRQ. An IRQ-free failure retains the unit but
        // has already consumed the source-clock reference: never delete twice.
        state_ = State::Quarantined;
        quarantine_error_ = result;
        return result;
    }
    handle_ = nullptr;
    state_ = State::Closed;
    accumulate_ = false;
    enable_attempted_ = false;
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

esp_err_t PcntDriver::enable() {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    enable_attempted_ = true;
    const auto result = pcnt_unit_enable(handle_);
    state_ = result == ESP_OK ? State::Enabled : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::disable() {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = pcnt_unit_disable(handle_);
    state_ = result == ESP_OK ? State::Initialized : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::start() {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = pcnt_unit_start(handle_);
    state_ = result == ESP_OK ? State::Running : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::stop() {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Running) return ESP_ERR_INVALID_STATE;
    const auto result = pcnt_unit_stop(handle_);
    state_ = result == ESP_OK ? State::Enabled : State::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::add_channel(const ChannelConfig& config, ChannelId& channel) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (config.edge_gpio < -1 || config.level_gpio < -1 || !valid_edge(config.rising_action) ||
        !valid_edge(config.falling_action) || !valid_level(config.high_action) || !valid_level(config.low_action))
        return ESP_ERR_INVALID_ARG;
    ChannelId slot = 0;
    while (slot < max_channels && channels_[slot]) ++slot;
    if (slot == max_channels) return ESP_ERR_NOT_FOUND;
    pcnt_chan_config_t native{};
    native.edge_gpio_num = config.edge_gpio;
    native.level_gpio_num = config.level_gpio;
    native.flags.invert_edge_input = config.invert_edge;
    native.flags.invert_level_input = config.invert_level;
    native.flags.virt_edge_io_level = config.virtual_edge_high;
    native.flags.virt_level_io_level = config.virtual_level_high;
    pcnt_channel_handle_t created = nullptr;
    auto result = pcnt_new_channel(handle_, &native, &created);
    if (result != ESP_OK) return result;
    channels_[slot] = created;
    result = pcnt_channel_set_edge_action(created, config.rising_action, config.falling_action);
    if (result == ESP_OK) result = pcnt_channel_set_level_action(created, config.high_action, config.low_action);
    if (result != ESP_OK) {
        if (pcnt_del_channel(created) == ESP_OK) channels_[slot] = nullptr;
        else state_ = State::RecoveryRequired;
        return result;
    }
    channel = slot;
    return ESP_OK;
#else
    (void)config; (void)channel;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::remove_channel(ChannelId channel) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (channel >= max_channels || !channels_[channel]) return ESP_ERR_INVALID_ARG;
    const auto result = pcnt_del_channel(channels_[channel]);
    if (result == ESP_OK) channels_[channel] = nullptr;
    else state_ = State::RecoveryRequired;
    return result;
#else
    (void)channel;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::set_glitch_filter(std::uint32_t max_glitch_ns) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (max_glitch_ns > max_filter_ns) return ESP_ERR_INVALID_ARG;
    const pcnt_glitch_filter_config_t config{max_glitch_ns};
    return pcnt_unit_set_glitch_filter(handle_, max_glitch_ns ? &config : nullptr);
#else
    (void)max_glitch_ns;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::register_watch_callback(pcnt_watch_cb_t callback, void* context) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized || enable_attempted_) return ESP_ERR_INVALID_STATE;
    const pcnt_event_callbacks_t callbacks{callback ? callback : (accumulate_ ? preserve_accumulation : nullptr)};
    return pcnt_unit_register_event_callbacks(handle_, &callbacks, callback ? context : nullptr);
#else
    (void)callback; (void)context;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::add_watch_point(int value) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (value < low_limit_ || value > high_limit_) return ESP_ERR_INVALID_ARG;
    WatchPoint* free_slot = nullptr;
    for (auto& point : watch_points_) {
        if (point.used && point.value == value) return ESP_ERR_INVALID_STATE;
        if (!point.used && !free_slot) free_slot = &point;
    }
    if (!free_slot) return ESP_ERR_NOT_FOUND;
    const auto result = pcnt_unit_add_watch_point(handle_, value);
    if (result == ESP_OK) *free_slot = WatchPoint{value, true};
    return result;
#else
    (void)value;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::remove_watch_point(int value) {
#if SOC_PCNT_SUPPORTED
    if (state_ != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (accumulate_ && (value == low_limit_ || value == high_limit_)) return ESP_ERR_INVALID_STATE;
    for (auto& point : watch_points_) {
        if (!point.used || point.value != value) continue;
        const auto result = pcnt_unit_remove_watch_point(handle_, value);
        if (result == ESP_OK) point.used = false;
        else state_ = State::RecoveryRequired;
        return result;
    }
    return ESP_ERR_INVALID_ARG;
#else
    (void)value;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::clear_count() {
#if SOC_PCNT_SUPPORTED
    return usable() ? pcnt_unit_clear_count(handle_) : ESP_ERR_INVALID_STATE;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t PcntDriver::get_count(int& count) const {
#if SOC_PCNT_SUPPORTED
    if (!usable()) return ESP_ERR_INVALID_STATE;
    int value = 0;
    const auto result = pcnt_unit_get_count(handle_, &value);
    if (result == ESP_OK) count = value;
    return result;
#else
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

} // namespace espos::drivers

#include "Fake.h"
#include <array>
#include <cstdlib>
#include <vector>

struct pcnt_unit_t {
    bool allocated = false, enabled = false, running = false, interrupt_enabled = false;
    int raw_count = 0, accumulated = 0;
    pcnt_unit_config_t config{};
    pcnt_watch_cb_t callback = nullptr;
    void* context = nullptr;
    std::array<int, 8> watches{};
    std::array<bool, 8> watch_used{};
    std::uint32_t filter = 0;
};
struct pcnt_chan_t {
    pcnt_unit_t* unit = nullptr;
    pcnt_chan_config_t config{};
    pcnt_channel_edge_action_t rising = PCNT_CHANNEL_EDGE_ACTION_HOLD, falling = PCNT_CHANNEL_EDGE_ACTION_HOLD;
    pcnt_channel_level_action_t high = PCNT_CHANNEL_LEVEL_ACTION_KEEP, low = PCNT_CHANNEL_LEVEL_ACTION_KEEP;
};
namespace {
pcnt_unit_t unit;
std::array<pcnt_chan_t, 4> channels{};
std::vector<fake::Op> operations;
struct Failure { esp_err_t error = ESP_OK; bool mutate = false; unsigned nth = 0; };
std::array<Failure, static_cast<std::size_t>(fake::Op::End)> failures{};
std::array<unsigned, static_cast<std::size_t>(fake::Op::End)> counts{};
unsigned channel_limit = 2, watch_limit = 5;
Failure operation(fake::Op op) {
    operations.push_back(op);
    ++counts[static_cast<std::size_t>(op)];
    auto& failure = failures[static_cast<std::size_t>(op)];
    if (failure.nth && !--failure.nth) { const auto saved = failure; failure = {}; return saved; }
    return {};
}
bool valid(pcnt_unit_handle_t handle) { return handle == &unit && unit.allocated; }
bool valid(pcnt_channel_handle_t handle) {
    for (auto& channel : channels) if (handle == &channel) return channel.unit != nullptr;
    return false;
}
}
namespace fake {
void reset() {
    if (unit.allocated) std::abort();
    unit = {}; channels = {}; operations.clear(); failures = {}; counts = {};
    channel_limit = 2; watch_limit = 5;
}
void fail_next(Op op, esp_err_t error, bool mutate, unsigned nth) { failures[static_cast<std::size_t>(op)] = {error, mutate, nth}; }
unsigned calls(Op op) { return counts[static_cast<std::size_t>(op)]; }
std::size_t recorded_count() { return operations.size(); }
Op recorded(std::size_t index) { return operations.at(index); }
bool allocated() { return unit.allocated; }
unsigned live_channels() { unsigned result = 0; for (const auto& channel : channels) if (channel.unit) ++result; return result; }
pcnt_unit_config_t config() { return unit.config; }
pcnt_chan_config_t channel_config(unsigned index) { return channels.at(index).config; }
std::uint32_t filter_ns() { return unit.filter; }
void channel_capacity(unsigned value) { channel_limit = value; }
void watch_capacity(unsigned value) { watch_limit = value; }
bool fire_watch(int value) {
    if (!unit.enabled || !unit.interrupt_enabled) return false;
    for (std::size_t index = 0; index < unit.watches.size(); ++index) {
        if (!unit.watch_used[index] || unit.watches[index] != value) continue;
        if (unit.config.flags.accum_count && (value == unit.config.high_limit || value == unit.config.low_limit)) unit.accumulated += value;
        pcnt_watch_event_data_t event{value, PCNT_UNIT_ZERO_CROSS_NEG_POS};
        return unit.callback ? unit.callback(&unit, &event, unit.context) : false;
    }
    return false;
}
void pulse(int gpio, bool rising, bool level) {
    if (!unit.enabled || !unit.running) return;
    for (const auto& channel : channels) {
        if (!channel.unit || channel.config.edge_gpio_num != gpio) continue;
        const bool positive = rising != static_cast<bool>(channel.config.flags.invert_edge_input);
        const auto edge = positive ? channel.rising : channel.falling;
        const bool control = (channel.config.level_gpio_num == -1 ? static_cast<bool>(channel.config.flags.virt_level_io_level) : level)
                             != static_cast<bool>(channel.config.flags.invert_level_input);
        const auto level_action = control ? channel.high : channel.low;
        int delta = edge == PCNT_CHANNEL_EDGE_ACTION_INCREASE ? 1 : edge == PCNT_CHANNEL_EDGE_ACTION_DECREASE ? -1 : 0;
        if (level_action == PCNT_CHANNEL_LEVEL_ACTION_INVERSE) delta = -delta;
        if (level_action == PCNT_CHANNEL_LEVEL_ACTION_HOLD) delta = 0;
        if (!delta) continue;
        unit.raw_count += delta;
        const int value = unit.raw_count;
        if (value == unit.config.high_limit || value == unit.config.low_limit) unit.raw_count = 0;
        fire_watch(value);
    }
}
} // namespace fake

esp_err_t pcnt_new_unit(const pcnt_unit_config_t* config, pcnt_unit_handle_t* out) {
    const auto failure = operation(fake::Op::Create); if (failure.error) return failure.error;
    if (!config || !out || config->low_limit < -32768 || config->low_limit >= 0 || config->high_limit <= 0 || config->high_limit > 32767 || config->group_id != 0) return ESP_ERR_INVALID_ARG;
    if (unit.allocated) return ESP_ERR_NOT_FOUND;
    unit = {}; unit.allocated = true; unit.config = *config; unit.interrupt_enabled = config->flags.accum_count;
    *out = &unit; return ESP_OK;
}
esp_err_t pcnt_del_unit(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Delete); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (unit.enabled || fake::live_channels()) return ESP_ERR_INVALID_STATE;
    unit = {}; return ESP_OK;
}
esp_err_t pcnt_unit_enable(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Enable);
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (unit.enabled) return ESP_ERR_INVALID_STATE;
    if (failure.error && !failure.mutate) return failure.error;
    unit.enabled = true; return failure.error;
}
esp_err_t pcnt_unit_disable(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Disable);
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (!unit.enabled) return ESP_ERR_INVALID_STATE;
    if (failure.error && !failure.mutate) return failure.error;
    unit.enabled = false; return failure.error;
}
esp_err_t pcnt_unit_start(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Start);
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (!unit.enabled) return ESP_ERR_INVALID_STATE;
    if (failure.error && !failure.mutate) return failure.error;
    unit.running = true; return failure.error;
}
esp_err_t pcnt_unit_stop(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Stop);
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (!unit.enabled) return ESP_ERR_INVALID_STATE;
    if (failure.error && !failure.mutate) return failure.error;
    unit.running = false; return failure.error;
}
esp_err_t pcnt_new_channel(pcnt_unit_handle_t handle, const pcnt_chan_config_t* config, pcnt_channel_handle_t* out) {
    const auto failure = operation(fake::Op::ChannelCreate); if (failure.error) return failure.error;
    if (!valid(handle) || !config || !out || config->edge_gpio_num > 48 || config->level_gpio_num > 48) return ESP_ERR_INVALID_ARG;
    if (unit.enabled) return ESP_ERR_INVALID_STATE;
    for (unsigned index = 0; index < channel_limit && index < channels.size(); ++index) {
        if (channels[index].unit) continue;
        channels[index] = {}; channels[index].unit = handle; channels[index].config = *config;
        *out = &channels[index]; return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}
esp_err_t pcnt_del_channel(pcnt_channel_handle_t handle) {
    const auto failure = operation(fake::Op::ChannelDelete); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    if (unit.enabled) return ESP_ERR_INVALID_STATE;
    *handle = {}; return ESP_OK;
}
esp_err_t pcnt_channel_set_edge_action(pcnt_channel_handle_t handle, pcnt_channel_edge_action_t positive, pcnt_channel_edge_action_t negative) {
    const auto failure = operation(fake::Op::Edge); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    handle->rising = positive; handle->falling = negative; return ESP_OK;
}
esp_err_t pcnt_channel_set_level_action(pcnt_channel_handle_t handle, pcnt_channel_level_action_t high, pcnt_channel_level_action_t low) {
    const auto failure = operation(fake::Op::Level); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    handle->high = high; handle->low = low; return ESP_OK;
}
esp_err_t pcnt_unit_set_glitch_filter(pcnt_unit_handle_t handle, const pcnt_glitch_filter_config_t* filter) {
    const auto failure = operation(fake::Op::Filter); if (failure.error) return failure.error;
    if (!valid(handle) || (filter && filter->max_glitch_ns > 12787)) return ESP_ERR_INVALID_ARG;
    if (unit.enabled) return ESP_ERR_INVALID_STATE;
    unit.filter = filter ? filter->max_glitch_ns : 0; return ESP_OK;
}
esp_err_t pcnt_unit_register_event_callbacks(pcnt_unit_handle_t handle, const pcnt_event_callbacks_t* callbacks, void* context) {
    const auto failure = operation(fake::Op::Callback); if (failure.error) return failure.error;
    if (!valid(handle) || !callbacks) return ESP_ERR_INVALID_ARG;
    if (unit.enabled) return ESP_ERR_INVALID_STATE;
    unit.interrupt_enabled = callbacks->on_reach != nullptr; unit.callback = callbacks->on_reach; unit.context = context;
    return ESP_OK;
}
esp_err_t pcnt_unit_add_watch_point(pcnt_unit_handle_t handle, int value) {
    const auto failure = operation(fake::Op::WatchAdd); if (failure.error) return failure.error;
    if (!valid(handle) || value < unit.config.low_limit || value > unit.config.high_limit) return ESP_ERR_INVALID_ARG;
    for (std::size_t index = 0; index < unit.watches.size(); ++index) if (unit.watch_used[index] && unit.watches[index] == value) return ESP_ERR_INVALID_STATE;
    for (unsigned index = 0; index < watch_limit && index < unit.watches.size(); ++index) {
        if (unit.watch_used[index]) continue;
        unit.watch_used[index] = true; unit.watches[index] = value; return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}
esp_err_t pcnt_unit_remove_watch_point(pcnt_unit_handle_t handle, int value) {
    const auto failure = operation(fake::Op::WatchRemove); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    for (std::size_t index = 0; index < unit.watches.size(); ++index) {
        if (!unit.watch_used[index] || unit.watches[index] != value) continue;
        unit.watch_used[index] = false; return ESP_OK;
    }
    return ESP_ERR_INVALID_STATE;
}
esp_err_t pcnt_unit_clear_count(pcnt_unit_handle_t handle) {
    const auto failure = operation(fake::Op::Clear); if (failure.error) return failure.error;
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    unit.raw_count = 0; unit.accumulated = 0; return ESP_OK;
}
esp_err_t pcnt_unit_get_count(pcnt_unit_handle_t handle, int* value) {
    const auto failure = operation(fake::Op::Read);
    if (failure.error) { if (value) *value = -12345; return failure.error; }
    if (!valid(handle) || !value) return ESP_ERR_INVALID_ARG;
    *value = unit.raw_count + unit.accumulated; return ESP_OK;
}

#include "Fake.h"
#include <cstdlib>

namespace {
enum class State { Initialized, Enabled, Running };
}
struct gptimer_t {
    bool allocated = false;
    State state = State::Initialized;
    gptimer_config_t config{};
    gptimer_alarm_config_t alarm{};
    bool alarm_enabled = false;
    gptimer_alarm_cb_t callback = nullptr;
    void* context = nullptr;
    std::uint64_t count = 0;
    std::uint64_t captured = 0;
};
namespace {
gptimer_t timer;
struct Fault { esp_err_t error = ESP_OK; bool after = false; };
std::array<Fault, static_cast<std::size_t>(fake::Operation::Count)> faults;
std::array<std::size_t, static_cast<std::size_t>(fake::Operation::Count)> counts;
std::array<fake::Operation, 512> trace;
std::size_t trace_size = 0;
Fault enter(fake::Operation op) {
    auto index = static_cast<std::size_t>(op);
    ++counts[index];
    if (trace_size == trace.size()) std::abort();
    trace[trace_size++] = op;
    auto result = faults[index];
    faults[index] = {};
    return result;
}
bool valid(gptimer_handle_t handle) { return handle == &timer && timer.allocated; }
esp_err_t transition(gptimer_handle_t handle, fake::Operation op, State before, State after) {
    const auto fault = enter(op);
    if (!valid(handle)) return ESP_ERR_INVALID_ARG;
    // ESP-IDF 6.1 start/stop are idempotent at their destination states.
    if ((op == fake::Operation::Start || op == fake::Operation::Stop) && timer.state == after)
        return fault.error;
    if (timer.state != before) return ESP_ERR_INVALID_STATE;
    if (fault.error && !fault.after) return fault.error;
    timer.state = after;
    return fault.error;
}
}
namespace fake {
void reset() { if (timer.allocated) std::abort(); timer = {}; faults = {}; counts = {}; trace_size = 0; }
void fail_next(Operation op, esp_err_t error, bool after) { faults[static_cast<std::size_t>(op)] = {error, after}; }
std::size_t calls(Operation op) { return counts[static_cast<std::size_t>(op)]; }
Operation recorded(std::size_t index) { return trace.at(index); }
std::size_t recorded_count() { return trace_size; }
const gptimer_config_t& config() { return timer.config; }
const gptimer_alarm_config_t& alarm() { return timer.alarm; }
bool alarm_enabled() { return timer.alarm_enabled; }
bool allocated() { return timer.allocated; }
bool fire() {
    if (!timer.allocated || timer.state != State::Running || !timer.alarm_enabled || !timer.callback) return false;
    const gptimer_alarm_event_data_t event{timer.alarm.alarm_count, timer.alarm.alarm_count};
    timer.count = timer.alarm.flags.auto_reload_on_alarm ? timer.alarm.reload_count : timer.alarm.alarm_count;
    if (!timer.alarm.flags.auto_reload_on_alarm) timer.alarm_enabled = false;
    return timer.callback(&timer, &event, timer.context);
}
}
esp_err_t gptimer_new_timer(const gptimer_config_t* config, gptimer_handle_t* output) {
    auto fault = enter(fake::Operation::Create);
    if (fault.error) return fault.error;
    if (timer.allocated) return ESP_ERR_NOT_FOUND;
    timer = {}; timer.allocated = true; timer.config = *config; *output = &timer; return ESP_OK;
}
esp_err_t gptimer_del_timer(gptimer_handle_t handle) {
    auto fault = enter(fake::Operation::Delete);
    if (!valid(handle) || timer.state != State::Initialized) return ESP_ERR_INVALID_STATE;
    if (fault.error) return fault.error;
    timer = {}; return ESP_OK;
}
esp_err_t gptimer_enable(gptimer_handle_t handle) { return transition(handle, fake::Operation::Enable, State::Initialized, State::Enabled); }
esp_err_t gptimer_disable(gptimer_handle_t handle) { return transition(handle, fake::Operation::Disable, State::Enabled, State::Initialized); }
esp_err_t gptimer_start(gptimer_handle_t handle) { return transition(handle, fake::Operation::Start, State::Enabled, State::Running); }
esp_err_t gptimer_stop(gptimer_handle_t handle) { return transition(handle, fake::Operation::Stop, State::Running, State::Enabled); }
esp_err_t gptimer_register_event_callbacks(gptimer_handle_t handle, const gptimer_event_callbacks_t* callbacks, void* context) {
    auto fault = enter(fake::Operation::Callback);
    if (fault.error) return fault.error;
    if (!valid(handle) || timer.state != State::Initialized) return ESP_ERR_INVALID_STATE;
    timer.callback = callbacks->on_alarm; timer.context = context; return ESP_OK;
}
esp_err_t gptimer_set_alarm_action(gptimer_handle_t handle, const gptimer_alarm_config_t* alarm) {
    auto fault = enter(fake::Operation::Alarm);
    if (fault.error) return fault.error;
    if (!valid(handle)) return ESP_ERR_INVALID_STATE;
    timer.alarm_enabled = alarm != nullptr;
    timer.alarm = alarm ? *alarm : gptimer_alarm_config_t{}; return ESP_OK;
}
esp_err_t gptimer_set_raw_count(gptimer_handle_t handle, std::uint64_t count) {
    auto fault = enter(fake::Operation::SetCount);
    if (fault.error) return fault.error;
    if (!valid(handle)) return ESP_ERR_INVALID_STATE;
    timer.count = count; return ESP_OK;
}
esp_err_t gptimer_get_raw_count(gptimer_handle_t handle, std::uint64_t* count) {
    auto fault = enter(fake::Operation::GetCount);
    if (fault.error) return fault.error;
    if (!valid(handle)) return ESP_ERR_INVALID_STATE;
    timer.captured = timer.count;
    *count = timer.captured; return ESP_OK;
}
esp_err_t gptimer_get_captured_count(gptimer_handle_t handle, std::uint64_t* count) {
    auto fault = enter(fake::Operation::GetCaptured);
    if (fault.error) return fault.error;
    if (!valid(handle)) return ESP_ERR_INVALID_STATE;
    *count = timer.captured; return ESP_OK;
}
esp_err_t gptimer_get_resolution(gptimer_handle_t handle, std::uint32_t* output) {
    auto fault = enter(fake::Operation::Resolution);
    if (fault.error) return fault.error;
    if (!valid(handle)) return ESP_ERR_INVALID_STATE;
    *output = timer.config.resolution_hz; return ESP_OK;
}

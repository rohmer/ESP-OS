#pragma once
#include "Fake.h"
#include "freertos/FreeRTOS.h"
#include <cstdint>
namespace espos {
using TaskId = std::uint64_t;
inline constexpr TaskId invalid_task_id = 0;
struct TaskOptions { const char* name; std::uint32_t stack_bytes; unsigned priority; };
class TaskContext {
public:
    bool stop_requested() const { return fake::state.cancel_requested; }
    bool delay(TickType_t) { if (fake::state.cancel_on_delay) fake::state.cancel_requested = true; return !stop_requested(); }
};
using TaskFunction = void(*)(TaskContext&, void*);
class TaskScheduler {
public:
    static TaskScheduler& instance() { static TaskScheduler value; return value; }
    void reset() { *this = {}; }
    esp_err_t create(const TaskOptions&, TaskFunction fn, void* arg, TaskId& id) {
        ++creates;
        if (create_error != ESP_OK) { id = invalid_task_id; return create_error; }
        function = fn; argument = arg; active = true; complete = false;
        if (inline_completion) run();
        id = 1; return ESP_OK;
    }
    esp_err_t request_stop(TaskId) { ++stop_requests; fake::state.cancel_requested = true; return stop_error; }
    esp_err_t join(TaskId, TickType_t ticks) {
        ++joins;
        if (join_error != ESP_OK) return join_error;
        if (!complete && ticks && finish_on_join) run();
        return complete ? ESP_OK : ESP_ERR_TIMEOUT;
    }
    esp_err_t release(TaskId) {
        ++releases;
        if (release_error != ESP_OK) return release_error;
        if (!complete) return ESP_ERR_INVALID_STATE;
        active = false; function = nullptr; return ESP_OK;
    }
    void run(bool mark_complete = true) { TaskContext context; function(context, argument); complete = mark_complete; }
    void finish() { complete = true; }
    esp_err_t create_error = ESP_OK, join_error = ESP_OK, release_error = ESP_OK, stop_error = ESP_OK;
    bool inline_completion = false, finish_on_join = false, active = false, complete = false;
    unsigned creates = 0, joins = 0, releases = 0, stop_requests = 0;
private:
    TaskFunction function = nullptr;
    void* argument = nullptr;
};
}

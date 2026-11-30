#pragma once

#include <cstdint>
#include "esp_err.h"

namespace espos::keyboard {

enum class StartupState { Stopped, Starting, Ready, Stopping, Failed };

struct StartupStatus {
    StartupState state = StartupState::Stopped;
    // NOT_FINISHED while starting; otherwise the last native startup/shutdown
    // result. A successful task creation alone never reports Ready.
    esp_err_t error = ESP_OK;
};

// Start after the trie/storage prerequisites have become ready. Returns once
// task creation is accepted; poll startup_status() for Ready or Failed.
// Idempotent while Starting/Ready. Call stop_startup() before restarting a
// completed task. Lifecycle calls require task context and external serialization.
esp_err_t begin_startup();

// Thread-safe snapshot. Ready means LVGL, board display and application UI
// initialization succeeded. The UI task owns all LVGL operations.
StartupStatus startup_status();

// Cooperative stop: request task exit, wait, then release its scheduler record.
// Timeout retains the record for a later retry. Never forcibly deletes a task
// while it may be using LVGL or a display callback. Zero performs a nonblocking
// join attempt. Must be called from another task, not the UI task.
esp_err_t stop_startup(std::uint32_t timeout_ms = 5000);

// Compatibility entry point. Starts asynchronously and logs creation failures.
void start_keyboard();

}  // namespace espos::keyboard

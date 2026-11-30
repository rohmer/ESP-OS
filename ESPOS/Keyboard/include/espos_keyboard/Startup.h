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

// Start the panel and graphical boot overlay immediately, without loading the
// application/keyboard or waiting for storage, sensors, trie or input devices.
// Ready is published only after an initial LVGL refresh has run. Task context;
// externally serialize lifecycle calls. Repeated active requests are idempotent.
esp_err_t begin_boot_screen();
StartupStatus boot_screen_status();

// Thread-safe, bounded status mailbox. The LVGL task copies/applies these values;
// callers never touch LVGL. Percent is clamped to 0..100 and never decreases.
// Failure latches a visible red error screen until reset, stop or an explicit
// successful finish from the startup coordinator. Text is copied.
void update_boot_progress(unsigned percent, const char* text, bool failed = false);
// Request handover after the complete startup graph is ready. The boot overlay
// remains on top of authored screen loads until this request reaches the UI task.
// This acknowledges successful startup, including any optional service errors.
void finish_boot_screen();

// Start after the trie/storage prerequisites have become ready. Returns once
// task creation is accepted; poll startup_status() for Ready or Failed.
// Idempotent while Starting/Ready. Call stop_startup() before restarting a
// completed task. Lifecycle calls require task context and external serialization.
esp_err_t begin_startup();

// Thread-safe snapshot. Ready means LVGL, board display, input devices and
// application UI initialization succeeded. When an early boot screen
// exists, application initialization reuses that same display task.
StartupStatus startup_status();

// Stop only the application UI on its owning thread and keep the boot renderer
// alive, allowing a failed startup to retain a readable error screen. A timeout
// retains borrowed application resources; retry before releasing prerequisites.
esp_err_t stop_application_startup(std::uint32_t timeout_ms = 5000);

// Cooperative stop: request task exit, wait, then release its scheduler record.
// Timeout retains the record for a later retry. Never forcibly deletes a task
// while it may be using LVGL or a display callback. Zero performs a nonblocking
// join attempt. Must be called from another task, not the UI task.
esp_err_t stop_startup(std::uint32_t timeout_ms = 5000);

// Compatibility entry point. Starts asynchronously and logs creation failures.
void start_keyboard();

}  // namespace espos::keyboard

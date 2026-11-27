#pragma once

#include <cstdint>

#include "soc/soc_caps.h"
#include "driver/gptimer.h"

namespace espos::drivers {

/** Owns one ESP-IDF GPTimer. The wrapper itself never allocates heap storage.
 *
 * All wrapper methods require task context and external serialization. Alarm
 * callbacks run in ISR context and must use ISR-safe SDK/FreeRTOS functions.
 * The SDK timer handle is borrowed; do not change its lifecycle outside this
 * wrapper. See README.md for callback lifetime and cache-disabled restrictions.
 */
class GpTimerDriver final {
public:
    struct Config {
#if SOC_GPTIMER_SUPPORTED
        gptimer_clock_source_t clock_source = GPTIMER_CLK_SRC_DEFAULT;
#else
        gptimer_clock_source_t clock_source{};
#endif
        gptimer_count_direction_t direction = GPTIMER_COUNT_UP;
        std::uint32_t resolution_hz = 1'000'000;
        int interrupt_priority = 0;
        bool shared_interrupt = false;
        bool allow_power_down = false;
    };

    struct Alarm {
        std::uint64_t alarm_count = 0;
        std::uint64_t reload_count = 0;
        bool auto_reload = false;
    };

    enum class State : std::uint8_t {
        Closed,
        Initialized,
        Enabled,
        Running,
        // SDK enable/disable can change state before reporting a later error.
        // Keep the handle for explicit close() recovery instead of guessing.
        RecoveryRequired,
    };

    GpTimerDriver() noexcept = default;
    // Aborts if SDK teardown fails with a live handle; use explicit close()
    // first when the application needs to recover from a shutdown error.
    ~GpTimerDriver() noexcept;
    GpTimerDriver(const GpTimerDriver&) = delete;
    GpTimerDriver& operator=(const GpTimerDriver&) = delete;
    GpTimerDriver(GpTimerDriver&&) = delete;
    GpTimerDriver& operator=(GpTimerDriver&&) = delete;

    static constexpr bool supported() noexcept
    {
#if SOC_GPTIMER_SUPPORTED
        return true;
#else
        return false;
#endif
    }
    esp_err_t open(const Config& config);
    esp_err_t open() { return open(Config{}); }
    // Stops, disables and deletes in that order. Idempotent when already closed.
    // On error the owned handle remains available for an explicit recovery call.
    esp_err_t close();

    esp_err_t enable();
    esp_err_t disable();
    esp_err_t start();
    esp_err_t stop();

    // Register or replace only while initialized (before enable). nullptr
    // unregisters the callback. Context is borrowed until successful close().
    esp_err_t register_alarm_callback(gptimer_alarm_cb_t callback, void* context = nullptr);
    esp_err_t set_alarm(const Alarm& alarm);
    esp_err_t clear_alarm();
    esp_err_t set_raw_count(std::uint64_t count);
    // Triggers a software capture of the live counter.
    esp_err_t get_raw_count(std::uint64_t& count) const;
    // Returns the last captured value without triggering another capture.
    esp_err_t get_captured_count(std::uint64_t& count) const;
    esp_err_t get_resolution(std::uint32_t& resolution_hz) const;

    bool is_open() const noexcept { return handle_ != nullptr; }
    bool is_enabled() const noexcept { return state_ == State::Enabled || state_ == State::Running; }
    bool is_running() const noexcept { return state_ == State::Running; }
    bool needs_recovery() const noexcept { return state_ == State::RecoveryRequired; }
    State state() const noexcept { return state_; }
    // Borrowed SDK handle: alarm callbacks may call the SDK's ISR-safe count or
    // alarm APIs, but must not enable/disable/start/stop/delete the timer.
    gptimer_handle_t native_handle() const noexcept { return handle_; }

private:
    bool usable() const noexcept { return handle_ && !needs_recovery(); }
    gptimer_handle_t handle_ = nullptr;
    State state_ = State::Closed;
};

} // namespace espos::drivers

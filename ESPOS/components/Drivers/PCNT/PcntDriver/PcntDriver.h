#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "soc/soc_caps.h"
#include "driver/pulse_cnt.h"

namespace espos::drivers {

/** Owns one ESP-IDF pulse counter and a bounded set of its channels/watchpoints.
 *
 * Methods require task context and external serialization. Watch callbacks run
 * in ISR context, directly through ESP-IDF (the ISR never dereferences this
 * wrapper). Keep callback contexts alive until successful close(). Registration
 * is frozen before the first enable attempt to avoid cross-core fn/context
 * replacement races in the SDK ISR; close/reopen to change it afterward.
 * Borrowed native handles must not have their
 * lifecycle/configuration changed outside this wrapper. No wrapper heap is used.
 */
class PcntDriver final {
public:
    using ChannelId = std::size_t;
    static constexpr std::size_t max_channels = 4;
    static constexpr std::size_t max_watch_points = 8;
    // Conservative ceiling above current chips' hardware filter range; prevents
    // uint32 multiplication overflow in ESP-IDF 6.1's APB width conversion.
    static constexpr std::uint32_t max_filter_ns = 1'000'000;
    static constexpr ChannelId invalid_channel = max_channels;

    struct Config {
        int low_limit = -32768;
        int high_limit = 32767;
        int group_id = 0;
#if SOC_PCNT_SUPPORTED
        pcnt_clock_source_t clock_source = PCNT_CLK_SRC_DEFAULT;
#else
        pcnt_clock_source_t clock_source{};
#endif
        int interrupt_priority = 0;
        // Installs and reserves both limit watchpoints for overflow compensation.
        bool accumulate_count = false;
    };

    struct ChannelConfig {
        int edge_gpio = -1;
        int level_gpio = -1;
        bool invert_edge = false;
        bool invert_level = false;
        bool virtual_edge_high = false;
        bool virtual_level_high = false;
        pcnt_channel_edge_action_t rising_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
        pcnt_channel_edge_action_t falling_action = PCNT_CHANNEL_EDGE_ACTION_HOLD;
        pcnt_channel_level_action_t high_action = PCNT_CHANNEL_LEVEL_ACTION_KEEP;
        pcnt_channel_level_action_t low_action = PCNT_CHANNEL_LEVEL_ACTION_KEEP;
    };

    enum class State : std::uint8_t {
        Closed, Initialized, Enabled, Running, RecoveryRequired,
        // SDK unit deletion may drop a shared clock reference before failing.
        // Retrying that deletion could corrupt another owner's clock reference.
        Quarantined,
    };

    PcntDriver() noexcept = default;
    // Fails fast if SDK teardown leaves a live resource; use close() explicitly
    // to handle an error/retry before destroying the callback's context.
    ~PcntDriver() noexcept;
    PcntDriver(const PcntDriver&) = delete;
    PcntDriver& operator=(const PcntDriver&) = delete;
    PcntDriver(PcntDriver&&) = delete;
    PcntDriver& operator=(PcntDriver&&) = delete;

    static constexpr bool supported() noexcept {
#if SOC_PCNT_SUPPORTED
        return true;
#else
        return false;
#endif
    }

    esp_err_t open(const Config& config);
    esp_err_t open() { return open(Config{}); }
    // Stops, disables, removes channels/watchpoints, then deletes the unit.
    // Idempotent. Teardown failures retain resources; pre-delete failures can
    // be retried. SDK unit-deletion failures quarantine the handle (see README).
    esp_err_t close();
    esp_err_t enable();
    esp_err_t disable();
    esp_err_t start();
    esp_err_t stop();

    // Configuration changes below require Initialized (disabled) state.
    // On success writes a slot index; output is unchanged on failure. A removed
    // index is invalid and can later be reused by add_channel().
    esp_err_t add_channel(const ChannelConfig& config, ChannelId& channel);
    esp_err_t remove_channel(ChannelId channel);
    // Width 0 disables filtering. Values >max_filter_ns fail before SDK; the
    // SDK validates smaller positive widths against the actual hardware clock.
    esp_err_t set_glitch_filter(std::uint32_t max_glitch_ns);
    // Before the first enable attempt only. nullptr removes the user callback.
    // Accumulated units preserve the internal
    // overflow interrupt with an IRAM no-op instead of disabling that interrupt.
    esp_err_t register_watch_callback(pcnt_watch_cb_t callback, void* context = nullptr);
    esp_err_t add_watch_point(int value);
    esp_err_t remove_watch_point(int value);

    // Adding a watchpoint does not reset a running count implicitly. Call
    // clear_count() after adding points to latch them in hardware before start.
    esp_err_t clear_count();
    esp_err_t get_count(int& count) const;

    State state() const noexcept { return state_; }
    bool is_open() const noexcept { return handle_ != nullptr; }
    bool is_enabled() const noexcept { return state_ == State::Enabled || state_ == State::Running; }
    bool is_running() const noexcept { return state_ == State::Running; }
    bool needs_recovery() const noexcept { return state_ == State::RecoveryRequired || is_quarantined(); }
    bool is_quarantined() const noexcept { return state_ == State::Quarantined; }
    std::size_t channel_count() const noexcept;
    std::size_t watch_point_count() const noexcept;
    pcnt_unit_handle_t native_handle() const noexcept { return handle_; }
    // Inspection only. Never delete/configure a borrowed handle outside wrapper.
    pcnt_channel_handle_t native_channel(ChannelId channel) const noexcept {
        return channel < max_channels ? channels_[channel] : nullptr;
    }

private:
    struct WatchPoint { int value = 0; bool used = false; };
    bool usable() const noexcept { return is_open() && !needs_recovery(); }
    pcnt_unit_handle_t handle_ = nullptr;
    std::array<pcnt_channel_handle_t, max_channels> channels_{};
    std::array<WatchPoint, max_watch_points> watch_points_{};
    State state_ = State::Closed;
    int low_limit_ = 0;
    int high_limit_ = 0;
    bool accumulate_ = false;
    bool enable_attempted_ = false;
    esp_err_t quarantine_error_ = ESP_OK;
};

} // namespace espos::drivers

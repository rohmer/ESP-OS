#pragma once

#include <cstddef>
#include <cstdint>

#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

namespace espos::drivers {

/** Owns an ESP-IDF 6.1 on-chip TWAI node using classical CAN frames.
 *
 * Construct in internal RAM, keep its address stable, and serialize task-side
 * control/TX calls. receive() is a task API; the SDK RX ISR copies into a fixed
 * static queue. Stop all receiving tasks before close(). See README.md.
 */
class TwaiController final {
public:
    static constexpr std::size_t max_rx_queue_depth = 16;

    struct Config {
        int tx_gpio = -1;
        int rx_gpio = -1;
        std::uint32_t bitrate = 500000;
        std::size_t rx_queue_depth = max_rx_queue_depth;
        int retry_count = 3;                 ///< -1 retries forever; otherwise 0..15.
        int intr_priority = 0;               ///< SDK default or explicit priority 1..3.
        std::uint16_t sample_point_permill = 0; ///< Zero selects SDK timing defaults.
        std::uint32_t timestamp_resolution_hz = 0; ///< Zero disables timestamps.
        bool listen_only = false;
        bool self_test = false;
        bool loopback = false;
    };

    struct Message {
        std::uint32_t identifier = 0;
        std::uint8_t data[8]{};
        std::uint8_t length = 0;              ///< Data bytes, or requested DLC for RTR.
        bool extended = false;               ///< 11-bit ID otherwise, 29-bit when true.
        bool remote = false;                 ///< RTR: no payload is transmitted.
        std::uint64_t timestamp = 0;          ///< RX SDK timestamp units, zero if disabled.
    };

    struct Statistics {
        std::uint32_t rx_dropped = 0;         ///< Fixed RX queue full; newest frame dropped.
        std::uint32_t rx_errors = 0;          ///< SDK RX failure or unsupported FD frame.
        std::uint32_t tx_completed = 0;
        std::uint32_t tx_failed = 0;          ///< Completion did not report successful TX.
    };

    TwaiController() noexcept = default;
    ~TwaiController() noexcept;
    TwaiController(const TwaiController&) = delete;
    TwaiController& operator=(const TwaiController&) = delete;
    TwaiController(TwaiController&&) = delete;
    TwaiController& operator=(TwaiController&&) = delete;

    /// Creates a disabled node. Filters may be configured before enable().
    esp_err_t open(const Config& config) noexcept;
    /// Aborts pending work and deletes the node; retains ownership on failure.
    esp_err_t close() noexcept;
    esp_err_t enable() noexcept;
    esp_err_t disable() noexcept;
    bool is_open() const noexcept { return node_ != nullptr; }
    bool is_enabled() const noexcept { return enabled_; }

    /// Copies caller data to stable internal storage, then queues it with IDF.
    /// If another message is pending, waits for it first. timeout_ms >= 0 or -1.
    esp_err_t transmit(const Message& message, int timeout_ms = 0) noexcept;
    /// Drains TX; ESP_OK means retired, not necessarily acknowledged on the bus.
    esp_err_t wait_tx_done(int timeout_ms = 0) noexcept;
    /// Copies the next queued frame to output. Timeout leaves output unchanged.
    esp_err_t receive(Message& output, int timeout_ms = 0) noexcept;
    Statistics statistics() const noexcept;

    esp_err_t get_info(twai_node_status_t& status,
                       twai_node_record_t* record = nullptr) const noexcept;
    /// Starts SDK bus-off recovery; completion is asynchronous, inspect get_info().
    esp_err_t recover() noexcept;
    esp_err_t configure_mask_filter(std::uint8_t index,
                                     const twai_mask_filter_config_t& filter) noexcept;
    esp_err_t configure_range_filter(std::uint8_t index,
                                      const twai_range_filter_config_t& filter) noexcept;

    /// Borrowed for SDK inspection only; do not delete, change callbacks, or TX.
    twai_node_handle_t native_handle() const noexcept { return node_; }

private:
    static bool IRAM_ATTR on_rx_done(twai_node_handle_t,
                                     const twai_rx_done_event_data_t*, void*) noexcept;
    static bool IRAM_ATTR on_tx_done(twai_node_handle_t,
                                     const twai_tx_done_event_data_t*, void*) noexcept;
    static TickType_t timeout_ticks(int timeout_ms) noexcept;
    void reset_rx_queue() noexcept;

    twai_node_handle_t node_ = nullptr;
    QueueHandle_t rx_queue_ = nullptr;
    bool enabled_ = false;
    bool ready_ = false;
    bool pending_tx_ = false;
    bool listen_only_ = false;
    std::uint8_t tx_payload_[8]{};
    twai_frame_t tx_frame_{};
    mutable portMUX_TYPE stats_mux_ = portMUX_INITIALIZER_UNLOCKED;
    Statistics stats_{};
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    StaticQueue_t rx_queue_control_{};
    std::uint8_t rx_storage_[max_rx_queue_depth * sizeof(Message)]{};
#endif
};

} // namespace espos::drivers

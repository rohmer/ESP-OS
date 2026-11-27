#pragma once

#include <cstddef>
#include <cstdint>
#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "driver/rmt_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace espos::drivers {

enum class RmtState { Closed, Initialized, Enabled, RecoveryRequired, Faulted };

/// Common channel settings. Zero memory_symbols selects one native memory block.
struct RmtChannelConfig {
    int gpio = -1;
    std::uint32_t resolution_hz = 1000000;
    std::size_t memory_symbols = 0;
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    rmt_clock_source_t clock_source = RMT_CLK_SRC_DEFAULT;
#else
    rmt_clock_source_t clock_source = 0;
#endif
    int interrupt_priority = 0; ///< SDK default, or a chip-supported priority 1..3.
    bool invert = false;
    bool with_dma = false;      ///< ESP_ERR_NOT_SUPPORTED on chips without RMT DMA.
};

/** Bounded symbol transmitter using ESP-IDF's copy encoder.
 * Keep the nonmovable object in internal RAM and serialize all task calls.
 * The SDK reads the member buffer asynchronously; callers may reuse their input
 * after transmit() returns. An outstanding transfer must be retired by wait_done()
 * before the next transmit(). close() stops transmission and releases SDK handles.
 */
class RmtTxDriver final {
public:
    static constexpr std::size_t max_symbols = 256;
    static constexpr bool supported() noexcept {
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
        return true;
#else
        return false;
#endif
    }
    using Config = RmtChannelConfig;
    RmtTxDriver() noexcept = default;
    ~RmtTxDriver() noexcept;
    RmtTxDriver(const RmtTxDriver&) = delete;
    RmtTxDriver& operator=(const RmtTxDriver&) = delete;
    RmtTxDriver(RmtTxDriver&&) = delete;
    RmtTxDriver& operator=(RmtTxDriver&&) = delete;

    esp_err_t open(const Config& config) noexcept; ///< Creates a disabled channel.
    esp_err_t enable() noexcept;
    esp_err_t disable() noexcept; ///< Aborts current waveform; retire before reuse.
    esp_err_t close() noexcept;   ///< Stops and releases; see fatal teardown policy.
    /// Copies 1..max_symbols complete symbols. No loop; SDK appends the stop marker.
    esp_err_t transmit(const rmt_symbol_word_t* symbols, std::size_t count,
                       bool end_level = false) noexcept;
    /// timeout_ms >= 0 or -1 (forever). Timeout preserves the pending data.
    esp_err_t wait_done(int timeout_ms = 0) noexcept;
    /// Only while Initialized. nullptr disables the carrier. IDF validates timings.
    esp_err_t configure_carrier(const rmt_carrier_config_t* config) noexcept;
    RmtState state() const noexcept { return state_; }
    bool is_open() const noexcept { return state_ != RmtState::Closed; }
    bool pending() const noexcept { return pending_; }

private:
    rmt_channel_handle_t channel_ = nullptr;
    rmt_encoder_handle_t encoder_ = nullptr;
    RmtState state_ = RmtState::Closed;
    esp_err_t fault_ = ESP_OK;
    bool pending_ = false;
    rmt_symbol_word_t symbols_[max_symbols]{};
};

/** One-shot bounded receiver. Construct in internal RAM at a stable address.
 * start_receive() arms the member buffer; receive() copies a completed capture
 * into task-owned output. No rearm until that capture is consumed. All public
 * methods are serialized task APIs; stop receiving tasks before close().
 */
class RmtRxDriver final {
public:
    static constexpr std::size_t max_symbols = 256;
    static constexpr bool supported() noexcept {
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
        return true;
#else
        return false;
#endif
    }
    using Config = RmtChannelConfig;
    RmtRxDriver() noexcept = default;
    ~RmtRxDriver() noexcept;
    RmtRxDriver(const RmtRxDriver&) = delete;
    RmtRxDriver& operator=(const RmtRxDriver&) = delete;
    RmtRxDriver(RmtRxDriver&&) = delete;
    RmtRxDriver& operator=(RmtRxDriver&&) = delete;

    esp_err_t open(const Config& config) noexcept;
    esp_err_t enable() noexcept;
    /// Only with no capture pending. Use close() to cancel an active capture.
    esp_err_t disable() noexcept;
    /// Cancels capture, quiesces the SDK ISR, then releases the static semaphore.
    esp_err_t close() noexcept;
    /// min_ns filters glitches; max_ns ends a frame after an idle level. min < max.
    esp_err_t start_receive(std::uint32_t min_ns, std::uint32_t max_ns) noexcept;
    /// Timeout leaves output/count unchanged. Insufficient capacity sets count to
    /// required symbols and returns ESP_ERR_INVALID_SIZE without consuming data.
    esp_err_t receive(rmt_symbol_word_t* output, std::size_t capacity,
                      std::size_t& count, int timeout_ms = 0) noexcept;
    esp_err_t configure_carrier(const rmt_carrier_config_t* config) noexcept;
    RmtState state() const noexcept { return state_; }
    bool is_open() const noexcept { return state_ != RmtState::Closed; }

private:
    static bool IRAM_ATTR on_done(rmt_channel_handle_t,
                                  const rmt_rx_done_event_data_t*, void*) noexcept;
    static TickType_t timeout_ticks(int timeout_ms) noexcept;
    void reset_capture() noexcept;
    rmt_channel_handle_t channel_ = nullptr;
    SemaphoreHandle_t done_ = nullptr;
    RmtState state_ = RmtState::Closed;
    esp_err_t fault_ = ESP_OK;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    bool active_ = false;
    bool completed_ = false;
    std::size_t count_ = 0;
    esp_err_t capture_result_ = ESP_OK;
#if configSUPPORT_STATIC_ALLOCATION
    StaticSemaphore_t semaphore_{};
#endif
    // Separate complete cache lines: DMA invalidation must not discard control data.
    alignas(128) rmt_symbol_word_t symbols_[max_symbols]{};
};

} // namespace espos::drivers

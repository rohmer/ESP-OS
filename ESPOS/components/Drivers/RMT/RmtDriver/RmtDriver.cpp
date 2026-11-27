#include "RmtDriver.h"
#include <cstdlib>
#include <cstring>

#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_encoder.h"
#include "esp_memory_utils.h"
#endif

namespace espos::drivers {
namespace {
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
bool valid_config(const RmtChannelConfig& config, bool tx) noexcept
{
    return (tx ? GPIO_IS_VALID_OUTPUT_GPIO(config.gpio) : GPIO_IS_VALID_GPIO(config.gpio)) &&
        config.resolution_hz && config.interrupt_priority >= 0 && config.interrupt_priority <= 3 &&
        (!config.memory_symbols || (!(config.memory_symbols & 1u) &&
          config.memory_symbols >= SOC_RMT_MEM_WORDS_PER_CHANNEL));
}
bool internal_object(const void* object, std::size_t size) noexcept
{
    return esp_ptr_internal(object) &&
        esp_ptr_internal(static_cast<const std::uint8_t*>(object) + size - 1);
}
#endif
}

RmtTxDriver::~RmtTxDriver() noexcept
{
    // Do not let an ISR/encoder retain a pointer into a destroyed member buffer.
    if (close() != ESP_OK) std::abort();
}

esp_err_t RmtTxDriver::open(const Config& config) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (state_ != RmtState::Closed) return ESP_ERR_INVALID_STATE;
    if (!valid_config(config, true) || !internal_object(this, sizeof(*this))) return ESP_ERR_INVALID_ARG;
#if !SOC_RMT_SUPPORT_DMA
    if (config.with_dma) return ESP_ERR_NOT_SUPPORTED;
#endif
    rmt_tx_channel_config_t native{};
    native.gpio_num = static_cast<gpio_num_t>(config.gpio);
    native.resolution_hz = config.resolution_hz;
    native.clk_src = config.clock_source;
    native.mem_block_symbols = config.memory_symbols ? config.memory_symbols : SOC_RMT_MEM_WORDS_PER_CHANNEL;
    native.trans_queue_depth = 1;
    native.intr_priority = config.interrupt_priority;
    native.flags.invert_out = config.invert;
    native.flags.with_dma = config.with_dma;
    auto result = rmt_new_tx_channel(&native, &channel_);
    if (result != ESP_OK && !channel_) return result;
    state_ = RmtState::Initialized;
    if (result == ESP_OK) {
        rmt_copy_encoder_config_t encoder_config{};
        result = rmt_new_copy_encoder(&encoder_config, &encoder_);
    }
    if (result != ESP_OK) {
        const auto cleanup = close();
        return cleanup == ESP_OK ? result : cleanup;
    }
    return ESP_OK;
#else
    (void)config; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtTxDriver::enable() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (state_ != RmtState::Initialized || !channel_ || !encoder_) return ESP_ERR_INVALID_STATE;
    const auto result = rmt_enable(channel_);
    state_ = result == ESP_OK ? RmtState::Enabled : RmtState::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtTxDriver::disable() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (state_ != RmtState::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = rmt_disable(channel_);
    state_ = result == ESP_OK ? RmtState::Initialized : RmtState::RecoveryRequired;
    // IDF can resume queued descriptors after re-enable. Keep the payload intact
    // until wait_done() retires them or close() destroys all transaction queues.
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtTxDriver::close() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (state_ == RmtState::Faulted) return fault_;
    if (channel_) {
        if (state_ == RmtState::Enabled || state_ == RmtState::RecoveryRequired) {
            const auto result = rmt_disable(channel_);
            if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
                state_ = RmtState::RecoveryRequired;
                return result;
            }
            // INVALID_STATE may mean an enable/disable error left INIT. Try
            // deletion once; its opaque error code cannot prove what was freed.
        }
        const auto result = rmt_del_channel(channel_);
        if (result != ESP_OK) {
            state_ = RmtState::Faulted;
            fault_ = result;
            return result;
        }
        channel_ = nullptr;
        pending_ = false;
    }
    if (encoder_) {
        const auto result = rmt_del_encoder(encoder_);
        if (result != ESP_OK) { state_ = RmtState::Faulted; fault_ = result; return result; }
        encoder_ = nullptr;
    }
    state_ = RmtState::Closed;
    fault_ = ESP_OK;
#endif
    return ESP_OK;
}

esp_err_t RmtTxDriver::transmit(const rmt_symbol_word_t* symbols, std::size_t count,
                               bool end_level) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (!symbols || !count || count > max_symbols) return ESP_ERR_INVALID_ARG;
    if (state_ != RmtState::Enabled || pending_) return ESP_ERR_INVALID_STATE;
    std::memcpy(symbols_, symbols, count * sizeof(*symbols));
    rmt_transmit_config_t config{};
    config.flags.eot_level = end_level;
    config.flags.queue_nonblocking = true;
    const auto result = rmt_transmit(channel_, encoder_, symbols_, count * sizeof(*symbols), &config);
    pending_ = result == ESP_OK;
    return result;
#else
    (void)symbols; (void)count; (void)end_level; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtTxDriver::wait_done(int timeout_ms) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    if (timeout_ms < -1) return ESP_ERR_INVALID_ARG;
    if (state_ != RmtState::Enabled) return ESP_ERR_INVALID_STATE;
    const auto result = rmt_tx_wait_all_done(channel_, timeout_ms);
    if (result == ESP_OK) pending_ = false;
    return result;
#else
    (void)timeout_ms; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtTxDriver::configure_carrier(const rmt_carrier_config_t* config) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    return state_ == RmtState::Initialized ? rmt_apply_carrier(channel_, config) : ESP_ERR_INVALID_STATE;
#else
    (void)config; return ESP_ERR_NOT_SUPPORTED;
#endif
}

RmtRxDriver::~RmtRxDriver() noexcept
{
    if (close() != ESP_OK) std::abort();
}

TickType_t RmtRxDriver::timeout_ticks(int timeout_ms) noexcept
{
    if (timeout_ms == -1) return portMAX_DELAY;
    const auto ticks = (std::uint64_t(timeout_ms) * configTICK_RATE_HZ + 999u) / 1000u;
    const auto maximum = std::uint64_t(portMAX_DELAY) - 1u;
    return static_cast<TickType_t>(ticks > maximum ? maximum : ticks);
}

void RmtRxDriver::reset_capture() noexcept
{
    portENTER_CRITICAL(&mux_);
    active_ = false;
    completed_ = false;
    count_ = 0;
    capture_result_ = ESP_OK;
    portEXIT_CRITICAL(&mux_);
}

esp_err_t RmtRxDriver::open(const Config& config) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (state_ != RmtState::Closed) return ESP_ERR_INVALID_STATE;
    if (!valid_config(config, false) || !internal_object(this, sizeof(*this))) return ESP_ERR_INVALID_ARG;
    if (config.with_dma && (!esp_ptr_dma_capable(symbols_) ||
        !esp_ptr_dma_capable(symbols_ + max_symbols - 1))) return ESP_ERR_INVALID_ARG;
#if !SOC_RMT_SUPPORT_DMA
    if (config.with_dma) return ESP_ERR_NOT_SUPPORTED;
#endif
    done_ = xSemaphoreCreateBinaryStatic(&semaphore_);
    if (!done_) return ESP_ERR_NO_MEM;
    reset_capture();
    rmt_rx_channel_config_t native{};
    native.gpio_num = static_cast<gpio_num_t>(config.gpio);
    native.resolution_hz = config.resolution_hz;
    native.clk_src = config.clock_source;
    native.mem_block_symbols = config.memory_symbols ? config.memory_symbols : SOC_RMT_MEM_WORDS_PER_CHANNEL;
    native.intr_priority = config.interrupt_priority;
    native.flags.invert_in = config.invert;
    native.flags.with_dma = config.with_dma;
    auto result = rmt_new_rx_channel(&native, &channel_);
    if (result == ESP_OK || channel_) state_ = RmtState::Initialized;
    if (result == ESP_OK) {
        rmt_rx_event_callbacks_t callbacks{};
        callbacks.on_recv_done = on_done;
        result = rmt_rx_register_event_callbacks(channel_, &callbacks, this);
    }
    if (result != ESP_OK) {
        const auto cleanup = close();
        return cleanup == ESP_OK ? result : cleanup;
    }
    return ESP_OK;
#else
    (void)config; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtRxDriver::enable() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (state_ != RmtState::Initialized) return ESP_ERR_INVALID_STATE;
    const auto result = rmt_enable(channel_);
    state_ = result == ESP_OK ? RmtState::Enabled : RmtState::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtRxDriver::disable() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (state_ != RmtState::Enabled) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&mux_);
    const bool active = active_;
    portEXIT_CRITICAL(&mux_);
    if (active) return ESP_ERR_INVALID_STATE; // close() is the quiescent cancellation operation.
    const auto result = rmt_disable(channel_);
    state_ = result == ESP_OK ? RmtState::Initialized : RmtState::RecoveryRequired;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtRxDriver::close() noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (state_ == RmtState::Faulted) return fault_;
    if (channel_) {
        if (state_ == RmtState::Enabled || state_ == RmtState::RecoveryRequired) {
            const auto result = rmt_disable(channel_);
            if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
                state_ = RmtState::RecoveryRequired; return result;
            }
        }
        const auto result = rmt_del_channel(channel_);
        if (result != ESP_OK) {
            state_ = RmtState::Faulted;
            fault_ = result;
            return result;
        }
        // IDF interrupt teardown has quiesced callbacks. Only now may the
        // callback context/semaphore/capture buffer be reset or destroyed.
        channel_ = nullptr;
    }
    if (done_) { vSemaphoreDelete(done_); done_ = nullptr; }
    reset_capture();
    state_ = RmtState::Closed;
    fault_ = ESP_OK;
#endif
    return ESP_OK;
}

esp_err_t RmtRxDriver::start_receive(std::uint32_t min_ns, std::uint32_t max_ns) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (!max_ns || min_ns >= max_ns) return ESP_ERR_INVALID_ARG;
    if (state_ != RmtState::Enabled) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&mux_);
    if (active_) { portEXIT_CRITICAL(&mux_); return ESP_ERR_INVALID_STATE; }
    active_ = true;
    completed_ = false;
    count_ = 0;
    capture_result_ = ESP_OK;
    portEXIT_CRITICAL(&mux_);
    rmt_receive_config_t config{};
    config.signal_range_min_ns = min_ns;
    config.signal_range_max_ns = max_ns;
    const auto result = rmt_receive(channel_, symbols_, sizeof symbols_, &config);
    // DMA/cache setup may fail after IDF has changed its internal state.
    if (result != ESP_OK) state_ = RmtState::RecoveryRequired;
    return result;
#else
    (void)min_ns; (void)max_ns; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtRxDriver::receive(rmt_symbol_word_t* output, std::size_t capacity,
                              std::size_t& count, int timeout_ms) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (!output || !capacity || timeout_ms < -1) return ESP_ERR_INVALID_ARG;
    if (state_ != RmtState::Enabled) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&mux_);
    const bool active = active_;
    portEXIT_CRITICAL(&mux_);
    if (!active) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(done_, timeout_ticks(timeout_ms)) != pdTRUE) return ESP_ERR_TIMEOUT;
    // The ISR publishes metadata before giving the semaphore; no rearm or
    // concurrent close is permitted, so copying outside the spinlock is safe.
    const auto result = capture_result_;
    if (result == ESP_OK && capacity < count_) {
        count = count_;
        xSemaphoreGive(done_);
        return ESP_ERR_INVALID_SIZE;
    }
    if (result == ESP_OK) {
        std::memcpy(output, symbols_, count_ * sizeof(*output));
        count = count_;
    }
    reset_capture();
    return result;
#else
    (void)output; (void)capacity; (void)count; (void)timeout_ms; return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t RmtRxDriver::configure_carrier(const rmt_carrier_config_t* config) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    return state_ == RmtState::Initialized ? rmt_apply_carrier(channel_, config) : ESP_ERR_INVALID_STATE;
#else
    (void)config; return ESP_ERR_NOT_SUPPORTED;
#endif
}

bool IRAM_ATTR RmtRxDriver::on_done(rmt_channel_handle_t,
                                    const rmt_rx_done_event_data_t* event, void* context) noexcept
{
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    auto* self = static_cast<RmtRxDriver*>(context);
    // Partial reception is deliberately disabled: only a final callback makes
    // the SDK-owned write buffer safe for task-side inspection and rearming.
    if (!event || !event->flags.is_last) return false;
    portENTER_CRITICAL_ISR(&self->mux_);
    if (!self->active_ || self->completed_) {
        portEXIT_CRITICAL_ISR(&self->mux_); return false;
    }
    self->completed_ = true;
    self->count_ = event->num_symbols;
    self->capture_result_ = event->received_symbols == self->symbols_ &&
        event->num_symbols <= max_symbols ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
    portEXIT_CRITICAL_ISR(&self->mux_);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(self->done_, &woken);
    return woken == pdTRUE;
#else
    (void)event; (void)context; return false;
#endif
}

} // namespace espos::drivers

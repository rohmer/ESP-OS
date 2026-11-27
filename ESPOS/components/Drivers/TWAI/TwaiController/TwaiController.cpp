#include "TwaiController.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>

#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
#include "driver/gpio.h"
#include "esp_memory_utils.h"
#include "esp_twai_onchip.h"
#endif

namespace espos::drivers {

static_assert(std::is_trivially_copyable_v<TwaiController::Message>,
              "FreeRTOS queues copy complete messages");

TwaiController::~TwaiController() noexcept
{
    // Returning with an installed ISR or retained TX pointer would outlive this
    // object's queue and payload. Explicit close() lets applications retry.
    if (close() != ESP_OK) std::abort();
}

void TwaiController::reset_rx_queue() noexcept
{
    if (rx_queue_) {
        vQueueDelete(rx_queue_); // Static queue: IDF does not free member storage.
        rx_queue_ = nullptr;
    }
}

TickType_t TwaiController::timeout_ticks(int timeout_ms) noexcept
{
    if (timeout_ms == -1) return portMAX_DELAY;
    // Round positive waits up; use 64-bit math to avoid pdMS_TO_TICKS overflow.
    const auto ticks = (std::uint64_t(timeout_ms) * configTICK_RATE_HZ + 999u) / 1000u;
    const auto maximum = std::uint64_t(portMAX_DELAY) - 1u;
    return static_cast<TickType_t>(ticks > maximum ? maximum : ticks);
}

esp_err_t TwaiController::open(const Config& config) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (node_ || rx_queue_) return ESP_ERR_INVALID_STATE;
    if (!GPIO_IS_VALID_OUTPUT_GPIO(config.tx_gpio) || !GPIO_IS_VALID_GPIO(config.rx_gpio) ||
        config.tx_gpio == config.rx_gpio || !config.bitrate || config.bitrate > 1000000u ||
        !config.rx_queue_depth || config.rx_queue_depth > max_rx_queue_depth ||
        config.retry_count < -1 || config.retry_count > 15 ||
        config.intr_priority < 0 || config.intr_priority > 3 ||
        config.sample_point_permill > 1000u ||
        (config.listen_only && (config.self_test || config.loopback))) return ESP_ERR_INVALID_ARG;
    // Both the ISR queue and SDK-retained TX bytes must remain cache accessible.
    if (!esp_ptr_internal(this) ||
        !esp_ptr_internal(reinterpret_cast<const std::uint8_t*>(this) + sizeof(*this) - 1))
        return ESP_ERR_INVALID_ARG;

    rx_queue_ = xQueueCreateStatic(static_cast<UBaseType_t>(config.rx_queue_depth),
                                   sizeof(Message), rx_storage_, &rx_queue_control_);
    if (!rx_queue_) return ESP_ERR_NO_MEM;
    portENTER_CRITICAL(&stats_mux_);
    stats_ = {};
    portEXIT_CRITICAL(&stats_mux_);
    twai_onchip_node_config_t native{};
    native.io_cfg.tx = static_cast<gpio_num_t>(config.tx_gpio);
    native.io_cfg.rx = static_cast<gpio_num_t>(config.rx_gpio);
    native.io_cfg.quanta_clk_out = static_cast<gpio_num_t>(-1);
    native.io_cfg.bus_off_indicator = static_cast<gpio_num_t>(-1);
    native.bit_timing.bitrate = config.bitrate;
    native.bit_timing.sp_permill = config.sample_point_permill;
    native.timestamp_resolution_hz = config.timestamp_resolution_hz;
    native.fail_retry_cnt = static_cast<std::int8_t>(config.retry_count);
    native.tx_queue_depth = 1; // Exactly one wrapper-owned stable TX slot.
    native.intr_priority = config.intr_priority;
    native.flags.enable_listen_only = config.listen_only;
    native.flags.enable_self_test = config.self_test;
    native.flags.enable_loopback = config.loopback;
    auto result = twai_new_node_onchip(&native, &node_);
    if (result != ESP_OK) {
        // The SDK normally clears the output on failure; retain an unexpected
        // partial handle rather than losing ownership if cleanup fails.
        if (node_) {
            const auto cleanup = close();
            return cleanup == ESP_OK ? result : cleanup;
        }
        reset_rx_queue();
        return result;
    }
    twai_event_callbacks_t callbacks{};
    callbacks.on_rx_done = on_rx_done;
    callbacks.on_tx_done = on_tx_done;
    result = twai_node_register_event_callbacks(node_, &callbacks, this);
    if (result != ESP_OK) {
        const auto cleanup = close();
        return cleanup == ESP_OK ? result : cleanup;
    }
    listen_only_ = config.listen_only;
    ready_ = true;
    return ESP_OK;
#else
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::close() noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (!node_) { reset_rx_queue(); return ESP_OK; }
    // Ask the SDK even if enable() previously failed: its implementation may
    // have changed hardware state before returning a late setup error.
    {
        auto result = twai_node_disable(node_);
        if (result != ESP_OK) {
            // IDF represents both explicit disable and a bus-off fault with
            // BUS_OFF. In a fault, disable reports INVALID_STATE; delete still
            // performs the SDK interrupt teardown, so it is safe to proceed.
            twai_node_status_t status{};
            if (result != ESP_ERR_INVALID_STATE ||
                twai_node_get_info(node_, &status, nullptr) != ESP_OK ||
                status.state != TWAI_ERROR_BUS_OFF) return result;
        } else enabled_ = false;
        // A bus-off fault can recover between get_info() and delete(). Retain
        // logical enabled state until deletion succeeds in that path, so a
        // failed deletion can retry disable() rather than strand an active node.
    }
    const auto result = twai_node_delete(node_);
    if (result != ESP_OK) return result;
    node_ = nullptr;
    enabled_ = false;
    ready_ = false;
    pending_tx_ = false;
    listen_only_ = false;
    tx_frame_ = {};
    reset_rx_queue();
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

esp_err_t TwaiController::enable() noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (!node_ || !ready_ || enabled_) return ESP_ERR_INVALID_STATE;
    const auto result = twai_node_enable(node_);
    if (result == ESP_OK) enabled_ = true;
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::disable() noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (!node_ || !enabled_) return ESP_ERR_INVALID_STATE;
    const auto result = twai_node_disable(node_);
    if (result == ESP_OK) enabled_ = false;
    // IDF may resume the retained frame on enable(). Keep its storage intact.
    return result;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::transmit(const Message& message, int timeout_ms) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (timeout_ms < -1 || message.length > 8 ||
        message.identifier > (message.extended ? 0x1fffffffu : 0x7ffu)) return ESP_ERR_INVALID_ARG;
    if (!node_ || !enabled_) return ESP_ERR_INVALID_STATE;
    if (listen_only_) return ESP_ERR_NOT_SUPPORTED;
    if (pending_tx_) {
        const auto result = wait_tx_done(timeout_ms);
        if (result != ESP_OK) return result;
    }
    tx_frame_ = {};
    tx_frame_.header.id = message.identifier;
    tx_frame_.header.dlc = message.length;
    tx_frame_.header.ide = message.extended;
    tx_frame_.header.rtr = message.remote;
    if (!message.remote && message.length) std::memcpy(tx_payload_, message.data, message.length);
    tx_frame_.buffer = tx_payload_;
    tx_frame_.buffer_len = message.remote ? 0 : message.length;
    const auto result = twai_node_transmit(node_, &tx_frame_, timeout_ms);
    pending_tx_ = result == ESP_OK;
    return result;
#else
    (void)message; (void)timeout_ms;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::wait_tx_done(int timeout_ms) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (timeout_ms < -1) return ESP_ERR_INVALID_ARG;
    if (!node_ || !enabled_) return ESP_ERR_INVALID_STATE;
    const auto result = twai_node_transmit_wait_all_done(node_, timeout_ms);
    if (result == ESP_OK) pending_tx_ = false;
    return result;
#else
    (void)timeout_ms;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::receive(Message& output, int timeout_ms) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    if (timeout_ms < -1) return ESP_ERR_INVALID_ARG;
    if (!node_ || !rx_queue_) return ESP_ERR_INVALID_STATE;
    Message received{};
    if (xQueueReceive(rx_queue_, &received, timeout_ticks(timeout_ms)) != pdTRUE) return ESP_ERR_TIMEOUT;
    output = received;
    return ESP_OK;
#else
    (void)output; (void)timeout_ms;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

TwaiController::Statistics TwaiController::statistics() const noexcept
{
    portENTER_CRITICAL(&stats_mux_);
    const auto result = stats_;
    portEXIT_CRITICAL(&stats_mux_);
    return result;
}

esp_err_t TwaiController::get_info(twai_node_status_t& status, twai_node_record_t* record) const noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    return node_ ? twai_node_get_info(node_, &status, record) : ESP_ERR_INVALID_STATE;
#else
    (void)status; (void)record;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::recover() noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    return node_ && enabled_ ? twai_node_recover(node_) : ESP_ERR_INVALID_STATE;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::configure_mask_filter(std::uint8_t index,
                                                const twai_mask_filter_config_t& filter) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    return node_ && !enabled_ ? twai_node_config_mask_filter(node_, index, &filter) : ESP_ERR_INVALID_STATE;
#else
    (void)index; (void)filter;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t TwaiController::configure_range_filter(std::uint8_t index,
                                                 const twai_range_filter_config_t& filter) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    return node_ && !enabled_ ? twai_node_config_range_filter(node_, index, &filter) : ESP_ERR_INVALID_STATE;
#else
    (void)index; (void)filter;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

bool IRAM_ATTR TwaiController::on_rx_done(twai_node_handle_t node,
                                          const twai_rx_done_event_data_t*, void* context) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    auto* self = static_cast<TwaiController*>(context);
    Message message{};
    twai_frame_t frame{};
    frame.buffer = message.data;
    frame.buffer_len = sizeof message.data;
    const auto result = twai_node_receive_from_isr(node, &frame);
    if (result != ESP_OK || frame.header.fdf || frame.header.brs || frame.header.dlc > 8 ||
        frame.header.id > (frame.header.ide ? 0x1fffffffu : 0x7ffu)) {
        portENTER_CRITICAL_ISR(&self->stats_mux_);
        ++self->stats_.rx_errors;
        portEXIT_CRITICAL_ISR(&self->stats_mux_);
        return false;
    }
    message.identifier = frame.header.id;
    message.length = static_cast<std::uint8_t>(frame.header.dlc);
    message.extended = frame.header.ide;
    message.remote = frame.header.rtr;
    if (message.remote) for (auto& byte : message.data) byte = 0;
    message.timestamp = frame.header.timestamp;
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(self->rx_queue_, &message, &woken) != pdTRUE) {
        portENTER_CRITICAL_ISR(&self->stats_mux_);
        ++self->stats_.rx_dropped;
        portEXIT_CRITICAL_ISR(&self->stats_mux_);
    }
    return woken == pdTRUE;
#else
    (void)node; (void)context;
    return false;
#endif
}

bool IRAM_ATTR TwaiController::on_tx_done(twai_node_handle_t,
                                          const twai_tx_done_event_data_t* event, void* context) noexcept
{
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED && configSUPPORT_STATIC_ALLOCATION
    auto* self = static_cast<TwaiController*>(context);
    portENTER_CRITICAL_ISR(&self->stats_mux_);
    ++self->stats_.tx_completed;
    if (!event->is_tx_success) ++self->stats_.tx_failed;
    portEXIT_CRITICAL_ISR(&self->stats_mux_);
#else
    (void)event; (void)context;
#endif
    return false;
}

} // namespace espos::drivers

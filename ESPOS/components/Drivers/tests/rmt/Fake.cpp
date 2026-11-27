#include "Fake.h"
#include <cstdlib>

struct rmt_channel_t { bool enabled = false, alive = false, poisoned = false; };
struct rmt_encoder_t { bool alive = false; };
namespace {
rmt_channel_t channel;
rmt_encoder_t encoder;
rmt_rx_done_callback_t callback = nullptr;
void* context = nullptr;
esp_err_t operation(fake::Operation op)
{
    ++fake::state.calls;
    if (fake::state.fail != op) return ESP_OK;
    fake::state.fail = fake::Operation::None;
    return fake::state.error;
}
void check(rmt_channel_handle_t value)
{
    if (value != &channel || !channel.alive || channel.poisoned) std::abort();
}
}
namespace fake {
State state;
void reset() { state = {}; channel = {}; encoder = {}; callback = nullptr; context = nullptr; }
void fail(Operation op, esp_err_t error) { state.fail = op; state.error = error; }
bool complete(std::size_t count, bool last, bool wrong_buffer)
{
    if (!callback || !channel.alive || state.quiesced) std::abort();
    for (std::size_t i = 0; i < count && i < state.rx_capacity; ++i) state.rx_data[i].val = static_cast<unsigned>(i + 10);
    rmt_rx_done_event_data_t event{};
    event.received_symbols = wrong_buffer ? nullptr : state.rx_data;
    event.num_symbols = count;
    event.flags.is_last = last;
    return callback(&channel, &event, context);
}
}

bool esp_ptr_internal(const void*) { return !fake::state.external; }
bool esp_ptr_dma_capable(const void*) { return fake::state.dma_capable; }
esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t* config, rmt_channel_handle_t* output)
{
    fake::state.tx = *config;
    const auto result = operation(fake::Operation::NewTx);
    if (result == ESP_OK) { channel.alive = true; fake::state.quiesced = false; *output = &channel; }
    return result;
}
esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t* config, rmt_channel_handle_t* output)
{
    fake::state.rx = *config;
    const auto result = operation(fake::Operation::NewRx);
    if (result == ESP_OK) { channel.alive = true; fake::state.quiesced = false; *output = &channel; }
    return result;
}
esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t*, rmt_encoder_handle_t* output)
{
    const auto result = operation(fake::Operation::Encoder);
    if (result == ESP_OK) { encoder.alive = true; *output = &encoder; }
    return result;
}
esp_err_t rmt_del_encoder(rmt_encoder_handle_t value)
{
    ++fake::state.delete_encoder_attempts;
    if (value != &encoder || !encoder.alive || channel.alive) std::abort();
    const auto result = operation(fake::Operation::DeleteEncoder);
    encoder.alive = false; // Model a possible late failure after release.
    if (result == ESP_OK) ++fake::state.deleted_encoders;
    return result;
}
esp_err_t rmt_enable(rmt_channel_handle_t value)
{
    check(value);
    const auto result = operation(fake::Operation::Enable);
    if (result == ESP_OK || fake::state.late_enable_failure) channel.enabled = true;
    return result;
}
esp_err_t rmt_disable(rmt_channel_handle_t value)
{
    check(value);
    const auto result = operation(fake::Operation::Disable);
    if (result != ESP_OK) return result;
    if (!channel.enabled) return ESP_ERR_INVALID_STATE;
    channel.enabled = false;
    fake::state.completed = true; // Interrupted TX is moved to the SDK complete queue.
    return ESP_OK;
}
esp_err_t rmt_del_channel(rmt_channel_handle_t value)
{
    check(value);
    ++fake::state.deletion_attempts;
    if (channel.enabled) return ESP_ERR_INVALID_STATE;
    if (fake::state.callback_before_delete && callback) fake::complete(2);
    const auto result = operation(fake::Operation::Delete);
    if (result != ESP_OK) { channel.poisoned = true; return result; }
    channel.alive = false;
    fake::state.quiesced = true;
    callback = nullptr;
    context = nullptr;
    ++fake::state.deleted_channels;
    return ESP_OK;
}
esp_err_t rmt_apply_carrier(rmt_channel_handle_t value, const rmt_carrier_config_t*) { check(value); ++fake::state.calls; return ESP_OK; }
esp_err_t rmt_transmit(rmt_channel_handle_t value, rmt_encoder_handle_t, const void* data, std::size_t bytes, const rmt_transmit_config_t* config)
{
    check(value);
    const auto result = operation(fake::Operation::Transmit);
    if (result != ESP_OK) return result;
    if (!channel.enabled) return ESP_ERR_INVALID_STATE;
    fake::state.tx_data = static_cast<const rmt_symbol_word_t*>(data);
    fake::state.tx_count = bytes / sizeof(rmt_symbol_word_t);
    fake::state.transmit = *config;
    fake::state.completed = false;
    return ESP_OK;
}
esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t value, int timeout)
{
    check(value);
    fake::state.wait_ms = timeout;
    const auto result = operation(fake::Operation::Wait);
    return result != ESP_OK ? result : fake::state.completed ? ESP_OK : ESP_ERR_TIMEOUT;
}
esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t value, const rmt_rx_event_callbacks_t* callbacks, void* ctx)
{
    check(value);
    const auto result = operation(fake::Operation::Register);
    if (result == ESP_OK) { callback = callbacks->on_recv_done; context = ctx; }
    return result;
}
esp_err_t rmt_receive(rmt_channel_handle_t value, void* buffer, std::size_t bytes, const rmt_receive_config_t* config)
{
    check(value);
    const auto result = operation(fake::Operation::Receive);
    if (result != ESP_OK && !fake::state.late_receive_failure) return result;
    fake::state.rx_data = static_cast<rmt_symbol_word_t*>(buffer);
    fake::state.rx_capacity = bytes / sizeof(rmt_symbol_word_t);
    fake::state.receive = *config;
    return result;
}
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t* storage)
{
    if (fake::state.fail_semaphore) return nullptr;
    *storage = {}; return storage;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t value, TickType_t ticks)
{
    if (!value || value->deleted) std::abort();
    fake::state.wait_ticks = ticks;
    if (!value->available) return pdFALSE;
    value->available = false; return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t value)
{
    if (!value || value->deleted) std::abort();
    value->available = true; return pdTRUE;
}
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t value, BaseType_t* woken)
{
    *woken = fake::state.woken ? pdTRUE : pdFALSE;
    return xSemaphoreGive(value);
}
void vSemaphoreDelete(SemaphoreHandle_t value)
{
    if (channel.alive || value->deleted) std::abort();
    value->deleted = true; ++fake::state.deleted_semaphores;
}

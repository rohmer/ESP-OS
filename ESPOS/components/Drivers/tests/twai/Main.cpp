#include "TWAI/TwaiController/TwaiController.h"
#include "TWAI/TwaiDriver/TwaiDriver.h"
#include "esp_twai_onchip.h"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#ifdef _WIN32
#include <crtdbg.h>
#include <windows.h>
#endif

using Controller = espos::drivers::TwaiController;
static unsigned checks = 0;
#define CHECK(value) do { ++checks; if (!(value)) { std::fprintf(stderr,"CHECK failed line %d: %s\n",__LINE__,#value); std::abort(); } } while(false)

struct twai_node_base { bool allocated = false, enabled = false, bus_off = false; };
namespace fake {
bool internal = true;
bool fail_queue = false, complete_wait = false, tx_success = true, in_rx = false;
bool partial_enable = false;
esp_err_t create_error = ESP_OK, register_error = ESP_OK, enable_error = ESP_OK,
          disable_error = ESP_OK, delete_error = ESP_OK, tx_error = ESP_OK, rx_error = ESP_OK;
twai_node_base node;
twai_onchip_node_config_t config;
twai_event_callbacks_t callbacks;
void* context = nullptr;
const twai_frame_t* retained = nullptr;
QueueHandle_t queue = nullptr;
unsigned new_calls = 0, delete_calls = 0, queue_deletes = 0, tx_calls = 0, receive_calls = 0,
         mask_calls = 0, range_calls = 0, recover_calls = 0;
int last_sdk_timeout = -2;
TickType_t last_rx_ticks = 0;
twai_frame_header_t incoming_header;
std::uint8_t incoming_data[8]{};
void reset()
{
    CHECK(!node.allocated && !queue);
    internal = true; fail_queue = complete_wait = in_rx = false; tx_success = true;
    partial_enable = false;
    create_error = register_error = enable_error = disable_error = delete_error = tx_error = rx_error = ESP_OK;
    node = {}; callbacks = {}; context = nullptr; retained = nullptr; config = {};
    new_calls = delete_calls = queue_deletes = tx_calls = receive_calls = mask_calls = range_calls = recover_calls = 0;
    last_sdk_timeout = -2; last_rx_ticks = 0; incoming_header = {};
}
void finish(bool success = true)
{
    CHECK(retained);
    twai_tx_done_event_data_t event{success, retained};
    if (callbacks.on_tx_done) CHECK(!callbacks.on_tx_done(&node, &event, context));
    retained = nullptr;
}
bool inject(std::uint32_t identifier, const char* data, std::size_t size, bool extended = false,
            bool remote = false, bool fd = false)
{
    CHECK(node.enabled && callbacks.on_rx_done && size <= 8);
    incoming_header = {};
    incoming_header.id = identifier; incoming_header.dlc = static_cast<std::uint16_t>(size);
    incoming_header.ide = extended; incoming_header.rtr = remote; incoming_header.fdf = fd;
    incoming_header.timestamp = 7654321;
    if (size) std::memcpy(incoming_data, data, size);
    in_rx = true;
    const auto woken = callbacks.on_rx_done(&node, nullptr, context);
    in_rx = false;
    return woken;
}
}

QueueHandle_t xQueueCreateStatic(UBaseType_t count, UBaseType_t size, std::uint8_t* data, StaticQueue_t* control)
{
    if (fake::fail_queue) return nullptr;
    CHECK(!fake::queue);
    *control = {data, size, count, 0, 0};
    fake::queue = control;
    return control;
}
void vQueueDelete(QueueHandle_t queue)
{
    CHECK(queue == fake::queue && !fake::node.allocated);
    ++fake::queue_deletes; fake::queue = nullptr;
}
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void* message, BaseType_t* woken)
{
    CHECK(fake::in_rx && queue == fake::queue);
    if (queue->count == queue->capacity) return pdFALSE;
    std::memcpy(queue->bytes + ((queue->begin + queue->count) % queue->capacity) * queue->item_size,
                message, queue->item_size);
    ++queue->count; *woken = pdTRUE;
    return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t queue, void* message, TickType_t ticks)
{
    CHECK(!fake::in_rx && queue == fake::queue);
    fake::last_rx_ticks = ticks;
    if (!queue->count) return pdFALSE;
    std::memcpy(message, queue->bytes + queue->begin * queue->item_size, queue->item_size);
    queue->begin = (queue->begin + 1) % queue->capacity; --queue->count;
    return pdTRUE;
}
esp_err_t twai_new_node_onchip(const twai_onchip_node_config_t* config, twai_node_handle_t* output)
{
    ++fake::new_calls; CHECK(!fake::node.allocated);
    if (fake::create_error != ESP_OK) return fake::create_error;
    fake::config = *config; fake::node.allocated = true; *output = &fake::node;
    return ESP_OK;
}
esp_err_t twai_node_register_event_callbacks(twai_node_handle_t node, const twai_event_callbacks_t* callbacks, void* context)
{
    CHECK(node == &fake::node && node->allocated && !node->enabled);
    if (fake::register_error != ESP_OK) return fake::register_error;
    fake::callbacks = *callbacks; fake::context = context;
    return ESP_OK;
}
esp_err_t twai_node_enable(twai_node_handle_t node)
{
    CHECK(node == &fake::node && node->allocated);
    if (fake::enable_error != ESP_OK) {
        if (fake::partial_enable) node->enabled = true;
        return fake::enable_error;
    }
    if (node->enabled) return ESP_ERR_INVALID_STATE;
    node->enabled = true; node->bus_off = false; return ESP_OK;
}
esp_err_t twai_node_disable(twai_node_handle_t node)
{
    CHECK(node == &fake::node && node->allocated);
    if (fake::disable_error != ESP_OK) return fake::disable_error;
    if (!node->enabled || node->bus_off) return ESP_ERR_INVALID_STATE;
    node->enabled = false; return ESP_OK;
}
esp_err_t twai_node_delete(twai_node_handle_t node)
{
    ++fake::delete_calls;
    CHECK(node == &fake::node && node->allocated);
    if (fake::delete_error != ESP_OK) return fake::delete_error;
    if (node->enabled && !node->bus_off) return ESP_ERR_INVALID_STATE;
    fake::callbacks = {}; fake::context = nullptr; fake::retained = nullptr;
    node->allocated = node->enabled = node->bus_off = false; return ESP_OK;
}
esp_err_t twai_node_transmit(twai_node_handle_t node, const twai_frame_t* frame, int timeout)
{
    CHECK(node == &fake::node && node->allocated && node->enabled);
    ++fake::tx_calls; fake::last_sdk_timeout = timeout;
    if (fake::tx_error != ESP_OK) return fake::tx_error;
    CHECK(!fake::retained); fake::retained = frame;
    return ESP_OK;
}
esp_err_t twai_node_transmit_wait_all_done(twai_node_handle_t node, int timeout)
{
    CHECK(node == &fake::node && node->allocated && node->enabled);
    fake::last_sdk_timeout = timeout;
    if (node->bus_off) return ESP_ERR_INVALID_STATE;
    if (fake::retained && fake::complete_wait) fake::finish(fake::tx_success);
    return fake::retained ? ESP_ERR_TIMEOUT : ESP_OK;
}
esp_err_t twai_node_receive_from_isr(twai_node_handle_t node, twai_frame_t* frame)
{
    CHECK(fake::in_rx && node == &fake::node);
    ++fake::receive_calls;
    if (fake::rx_error != ESP_OK) return fake::rx_error;
    CHECK(frame->buffer && frame->buffer_len == 8);
    frame->header = fake::incoming_header;
    std::memcpy(frame->buffer, fake::incoming_data, frame->header.dlc);
    return ESP_OK;
}
esp_err_t twai_node_get_info(twai_node_handle_t node, twai_node_status_t* status, twai_node_record_t* record)
{
    CHECK(node == &fake::node && node->allocated);
    if (status) { status->state = node->enabled && !node->bus_off ? TWAI_ERROR_ACTIVE : TWAI_ERROR_BUS_OFF; status->tx_queue_remaining = 1; }
    if (record) record->bus_err_num = 123;
    return ESP_OK;
}
esp_err_t twai_node_recover(twai_node_handle_t node)
{
    CHECK(node == &fake::node && node->allocated); ++fake::recover_calls;
    if (!node->bus_off) return ESP_ERR_INVALID_STATE;
    node->bus_off = false; return ESP_OK;
}
esp_err_t twai_node_config_mask_filter(twai_node_handle_t node, std::uint8_t, const twai_mask_filter_config_t*)
{ CHECK(node == &fake::node && node->allocated && !node->enabled); ++fake::mask_calls; return ESP_OK; }
esp_err_t twai_node_config_range_filter(twai_node_handle_t node, std::uint8_t, const twai_range_filter_config_t*)
{ CHECK(node == &fake::node && node->allocated && !node->enabled); ++fake::range_calls; return ESP_ERR_NOT_SUPPORTED; }

Controller::Config config()
{ Controller::Config result; result.tx_gpio = 4; result.rx_gpio = 5; return result; }

void lifecycle()
{
    fake::reset(); Controller device; auto c = config();
    CHECK(!device.is_open() && !device.is_enabled()); CHECK(device.close() == ESP_OK);
    CHECK(device.enable() == ESP_ERR_INVALID_STATE);
    CHECK(device.disable() == ESP_ERR_INVALID_STATE);
    CHECK(device.open(c) == ESP_OK);
    CHECK(device.is_open() && !device.is_enabled()); CHECK(fake::queue->capacity == 16);
    CHECK(fake::config.io_cfg.quanta_clk_out == -1 && fake::config.io_cfg.bus_off_indicator == -1);
    CHECK(fake::config.tx_queue_depth == 1 && fake::config.fail_retry_cnt == 3);
    CHECK(device.open(c) == ESP_ERR_INVALID_STATE);
    fake::enable_error = ESP_FAIL; CHECK(device.enable() == ESP_FAIL && !device.is_enabled());
    fake::enable_error = ESP_OK; CHECK(device.enable() == ESP_OK && device.is_enabled());
    CHECK(device.enable() == ESP_ERR_INVALID_STATE);
    fake::disable_error = ESP_FAIL; CHECK(device.close() == ESP_FAIL && device.is_open() && device.is_enabled());
    CHECK(fake::delete_calls == 0 && fake::queue_deletes == 0);
    fake::disable_error = ESP_OK; fake::delete_error = ESP_FAIL;
    CHECK(device.close() == ESP_FAIL && device.is_open() && !device.is_enabled());
    CHECK(fake::queue_deletes == 0);
    fake::delete_error = ESP_OK; CHECK(device.close() == ESP_OK && !device.is_open());
    CHECK(fake::queue_deletes == 1); CHECK(device.close() == ESP_OK);
    CHECK(device.open(c) == ESP_OK);
    fake::enable_error = ESP_FAIL; fake::partial_enable = true;
    CHECK(device.enable() == ESP_FAIL && !device.is_enabled() && fake::node.enabled);
    fake::enable_error = ESP_OK; fake::partial_enable = false;
    CHECK(device.close() == ESP_OK); // A late SDK enable failure is still releasable.
    CHECK(device.open(c) == ESP_OK && device.enable() == ESP_OK);
    fake::node.bus_off = true; fake::delete_error = ESP_FAIL;
    CHECK(device.close() == ESP_FAIL && device.is_enabled());
    fake::node.bus_off = false; fake::delete_error = ESP_OK;
    CHECK(device.close() == ESP_OK); // Recovery between status/delete remains retryable.
    CHECK(device.open(c) == ESP_OK && device.enable() == ESP_OK);
    fake::node.bus_off = true; CHECK(device.close() == ESP_OK); // Faulted SDK node safely deleted.

    auto invalid = c; invalid.tx_gpio = 34; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.rx_gpio = 40; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.rx_gpio = invalid.tx_gpio; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.bitrate = 0; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.bitrate = 1000001; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.rx_queue_depth = 0; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.rx_queue_depth = 17; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.retry_count = -2; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.retry_count = 16; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.intr_priority = 4; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.sample_point_permill = 1001; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    invalid = c; invalid.listen_only = invalid.loopback = true; CHECK(device.open(invalid) == ESP_ERR_INVALID_ARG);
    fake::internal = false; CHECK(device.open(c) == ESP_ERR_INVALID_ARG); fake::internal = true;
    fake::fail_queue = true; CHECK(device.open(c) == ESP_ERR_NO_MEM); fake::fail_queue = false;
    fake::create_error = ESP_ERR_NO_MEM; CHECK(device.open(c) == ESP_ERR_NO_MEM && !device.is_open());
    fake::create_error = ESP_OK; fake::register_error = ESP_FAIL;
    CHECK(device.open(c) == ESP_FAIL && !device.is_open());
    fake::delete_error = ESP_FAIL;
    CHECK(device.open(c) == ESP_FAIL && device.is_open());
    CHECK(device.enable() == ESP_ERR_INVALID_STATE); // Partial open only permits cleanup.
    fake::register_error = ESP_OK; fake::delete_error = ESP_OK;
    CHECK(device.close() == ESP_OK); CHECK(device.open(c) == ESP_OK); CHECK(device.close() == ESP_OK);
}

void transmission()
{
    fake::reset(); Controller device; CHECK(device.open(config()) == ESP_OK);
    Controller::Message message; message.identifier = 0x123; message.length = 3;
    std::memcpy(message.data, "one", 3);
    CHECK(device.transmit(message) == ESP_ERR_INVALID_STATE);
    CHECK(device.enable() == ESP_OK);
    message.length = 9; CHECK(device.transmit(message) == ESP_ERR_INVALID_ARG); message.length = 3;
    message.identifier = 0x800; CHECK(device.transmit(message) == ESP_ERR_INVALID_ARG);
    message.identifier = 0x20000000; message.extended = true; CHECK(device.transmit(message) == ESP_ERR_INVALID_ARG);
    message.identifier = 0x123; message.extended = false;
    CHECK(device.transmit(message, -2) == ESP_ERR_INVALID_ARG);
    CHECK(device.transmit(message, 123) == ESP_OK && fake::last_sdk_timeout == 123);
    const auto* retained = fake::retained;
    CHECK(retained && retained->buffer != message.data);
    message.identifier = 0x456; std::memcpy(message.data, "two", 3);
    CHECK(retained->header.id == 0x123 && std::memcmp(retained->buffer, "one", 3) == 0);
    CHECK(device.transmit(message, 12) == ESP_ERR_TIMEOUT);
    CHECK(fake::retained == retained && retained->header.id == 0x123);
    CHECK(std::memcmp(retained->buffer, "one", 3) == 0 && fake::tx_calls == 1);
    CHECK(device.wait_tx_done(-2) == ESP_ERR_INVALID_ARG);
    CHECK(device.disable() == ESP_OK); // Stored pointer survives stop/restart.
    CHECK(fake::retained == retained && std::memcmp(retained->buffer, "one", 3) == 0);
    CHECK(device.enable() == ESP_OK);
    fake::complete_wait = true; CHECK(device.transmit(message, 23) == ESP_OK);
    CHECK(fake::retained->header.id == 0x456 && std::memcmp(fake::retained->buffer, "two", 3) == 0);
    fake::tx_success = false; CHECK(device.wait_tx_done(-1) == ESP_OK);
    auto stats = device.statistics(); CHECK(stats.tx_completed == 2 && stats.tx_failed == 1);
    message.remote = true; message.extended = true; message.identifier = 0x1fffffff; message.length = 8;
    CHECK(device.transmit(message) == ESP_OK);
    CHECK(fake::retained->header.rtr && fake::retained->header.ide && fake::retained->header.dlc == 8);
    CHECK(fake::retained->buffer_len == 0);
    CHECK(device.close() == ESP_OK && !fake::retained); // Delete cancels without reusing live storage.

    auto c = config(); c.listen_only = true;
    CHECK(device.open(c) == ESP_OK && device.enable() == ESP_OK);
    CHECK(device.transmit(message) == ESP_ERR_NOT_SUPPORTED);
    CHECK(device.close() == ESP_OK);
    CHECK(device.open(config()) == ESP_OK && device.enable() == ESP_OK);
    fake::tx_error = ESP_FAIL; CHECK(device.transmit(message) == ESP_FAIL);
    fake::tx_error = ESP_OK; CHECK(device.transmit(message) == ESP_OK); CHECK(device.close() == ESP_OK);
}

void reception()
{
    fake::reset(); Controller device; Controller::Message output; output.identifier = 999;
    CHECK(device.receive(output) == ESP_ERR_INVALID_STATE);
    auto c = config(); c.rx_queue_depth = 2;
    CHECK(device.open(c) == ESP_OK && device.enable() == ESP_OK);
    CHECK(device.receive(output, -2) == ESP_ERR_INVALID_ARG);
    CHECK(device.receive(output, 1) == ESP_ERR_TIMEOUT && output.identifier == 999);
    CHECK(fake::last_rx_ticks == 1); // Positive sub-tick wait rounds up.
    CHECK(device.receive(output, -1) == ESP_ERR_TIMEOUT && fake::last_rx_ticks == portMAX_DELAY);
    CHECK(device.receive(output, INT_MAX) == ESP_ERR_TIMEOUT && fake::last_rx_ticks == 214748365u);
    CHECK(fake::inject(1, "abc", 3)); CHECK(fake::inject(0x12345, "de", 2, true));
    CHECK(!fake::inject(3, "f", 1)); CHECK(device.statistics().rx_dropped == 1);
    CHECK(device.receive(output) == ESP_OK && output.identifier == 1 && output.length == 3);
    CHECK(std::memcmp(output.data, "abc", 3) == 0 && output.timestamp == 7654321);
    CHECK(device.receive(output) == ESP_OK && output.identifier == 0x12345 && output.extended);
    CHECK(device.receive(output) == ESP_ERR_TIMEOUT);
    CHECK(fake::inject(5, "garbage!", 8, false, true));
    CHECK(device.receive(output) == ESP_OK && output.remote && output.length == 8);
    for (auto byte : output.data) CHECK(byte == 0);
    CHECK(!fake::inject(4, "q", 1, false, false, true));
    CHECK(device.statistics().rx_errors == 1 && device.receive(output) == ESP_ERR_TIMEOUT);
    fake::rx_error = ESP_FAIL; CHECK(!fake::inject(4, "q", 1));
    CHECK(device.statistics().rx_errors == 2);
    CHECK(device.close() == ESP_OK);
}

void filters()
{
    fake::reset(); Controller device;
    twai_mask_filter_config_t mask{}; twai_range_filter_config_t range{};
    twai_node_status_t status{}; twai_node_record_t record{};
    CHECK(device.get_info(status) == ESP_ERR_INVALID_STATE);
    CHECK(device.recover() == ESP_ERR_INVALID_STATE);
    CHECK(device.configure_mask_filter(0, mask) == ESP_ERR_INVALID_STATE);
    CHECK(device.open(config()) == ESP_OK);
    CHECK(device.configure_mask_filter(0, mask) == ESP_OK && fake::mask_calls == 1);
    CHECK(device.configure_range_filter(0, range) == ESP_ERR_NOT_SUPPORTED && fake::range_calls == 1);
    CHECK(device.get_info(status, &record) == ESP_OK && record.bus_err_num == 123);
    CHECK(device.enable() == ESP_OK);
    CHECK(device.configure_mask_filter(0, mask) == ESP_ERR_INVALID_STATE);
    CHECK(device.configure_range_filter(0, range) == ESP_ERR_INVALID_STATE);
    fake::node.bus_off = true;
    CHECK(device.get_info(status) == ESP_OK && status.state == TWAI_ERROR_BUS_OFF);
    CHECK(device.recover() == ESP_OK && fake::recover_calls == 1);
    CHECK(device.disable() == ESP_OK && device.close() == ESP_OK);

    struct Borrowed final : TwaiDriver {
        explicit Borrowed(twai_node_handle_t handle) : TwaiDriver("borrowed", {}, handle) {}
    };
    twai_node_handle_t native = nullptr; twai_onchip_node_config_t native_config{};
    CHECK(twai_new_node_onchip(&native_config, &native) == ESP_OK);
    CHECK(twai_node_enable(native) == ESP_OK);
    {
        Borrowed borrowed(native); std::uint8_t data = 9; twai_frame_t frame{};
        frame.buffer = &data; frame.buffer_len = 1;
        CHECK(borrowed.write_frame(frame, 10) == ESP_OK && fake::retained == &frame);
        fake::complete_wait = true; CHECK(borrowed.wait_tx_done(10) == ESP_OK);
    }
    CHECK(fake::node.allocated && fake::node.enabled); // Existing facade still borrows.
    CHECK(twai_node_disable(native) == ESP_OK && twai_node_delete(native) == ESP_OK);
}

int main(int argc, char** argv)
{
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    static_assert(!std::is_copy_constructible_v<Controller> && !std::is_move_constructible_v<Controller>);
#if !SOC_TWAI_SUPPORTED || !configSUPPORT_STATIC_ALLOCATION
    (void)argc; (void)argv;
    Controller unsupported; Controller::Message message; twai_node_status_t status{};
    twai_mask_filter_config_t mask{}; twai_range_filter_config_t range{};
    CHECK(unsupported.open(config()) == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.enable() == ESP_ERR_NOT_SUPPORTED && unsupported.disable() == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.transmit(message) == ESP_ERR_NOT_SUPPORTED && unsupported.receive(message) == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.wait_tx_done() == ESP_ERR_NOT_SUPPORTED && unsupported.get_info(status) == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.recover() == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.configure_mask_filter(0, mask) == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.configure_range_filter(0, range) == ESP_ERR_NOT_SUPPORTED);
    CHECK(unsupported.close() == ESP_OK && fake::new_calls == 0 && !fake::queue);
#else
    if (argc != 2) return 2;
    if (std::strcmp(argv[1], "lifecycle") == 0) lifecycle();
    else if (std::strcmp(argv[1], "transmission") == 0) transmission();
    else if (std::strcmp(argv[1], "reception") == 0) reception();
    else if (std::strcmp(argv[1], "filters") == 0) filters();
    else if (std::strcmp(argv[1], "destructor_failure") == 0) {
        fake::reset();
        { Controller live; CHECK(live.open(config()) == ESP_OK && live.enable() == ESP_OK);
          fake::disable_error = ESP_FAIL; std::puts("DESTRUCTOR_FAILURE_ARMED"); std::fflush(stdout); }
        return 8; // A successful process exit would leave an ISR pointing to dead storage.
    } else return 2;
#endif
    CHECK(!fake::node.allocated && !fake::queue);
    std::printf("TWAI contracts passed: %u checks\n", checks);
    return 0;
}

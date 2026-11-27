#include "RMT/RmtDriver/RmtDriver.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>
#if defined(_WIN32)
#include <crtdbg.h>
#endif
#if SOC_RMT_SUPPORTED
#include "Fake.h"
#endif

using namespace espos::drivers;
#define CHECK(expression) do { if (!(expression)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (false)
static_assert(!std::is_copy_constructible_v<RmtTxDriver> && !std::is_move_constructible_v<RmtTxDriver>);
static_assert(!std::is_copy_constructible_v<RmtRxDriver> && !std::is_move_constructible_v<RmtRxDriver>);

#if SOC_RMT_SUPPORTED
RmtChannelConfig config()
{
    RmtChannelConfig result;
    result.gpio = 5;
    return result;
}
void lifecycle()
{
    fake::reset();
    {
        RmtTxDriver tx;
        auto settings = config();
        settings.resolution_hz = 2000000;
        settings.memory_symbols = 96;
        settings.clock_source = 7;
        settings.invert = true;
        settings.interrupt_priority = 2;
        CHECK(tx.close() == ESP_OK);
        CHECK(tx.enable() == ESP_ERR_INVALID_STATE);
        CHECK(tx.open(settings) == ESP_OK);
        CHECK(fake::state.tx.gpio_num == 5 && fake::state.tx.resolution_hz == 2000000);
        CHECK(fake::state.tx.mem_block_symbols == 96 && fake::state.tx.trans_queue_depth == 1);
        CHECK(fake::state.tx.flags.invert_out && fake::state.tx.intr_priority == 2 && fake::state.tx.clk_src == 7);
        CHECK(tx.open(settings) == ESP_ERR_INVALID_STATE);
        CHECK(tx.configure_carrier(nullptr) == ESP_OK);
        CHECK(tx.enable() == ESP_OK);
        CHECK(tx.enable() == ESP_ERR_INVALID_STATE);
        CHECK(tx.configure_carrier(nullptr) == ESP_ERR_INVALID_STATE);
        CHECK(tx.disable() == ESP_OK);
        CHECK(tx.disable() == ESP_ERR_INVALID_STATE);
        CHECK(tx.close() == ESP_OK);
        CHECK(tx.state() == RmtState::Closed);
        CHECK(fake::state.deleted_channels == 1 && fake::state.deleted_encoders == 1);
        CHECK(tx.open(config()) == ESP_OK);
        CHECK(fake::state.tx.mem_block_symbols == SOC_RMT_MEM_WORDS_PER_CHANNEL);
    }
    CHECK(fake::state.deleted_channels == 2 && fake::state.deleted_encoders == 2);
    for (int test = 0; test < 6; ++test) {
        fake::reset();
        RmtTxDriver tx;
        auto settings = config();
        switch (test) {
        case 0: settings.gpio = 34; break;
        case 1: settings.resolution_hz = 0; break;
        case 2: settings.memory_symbols = 47; break;
        case 3: settings.interrupt_priority = -1; break;
        case 4: settings.interrupt_priority = 4; break;
        case 5: fake::state.external = true; break;
        }
        CHECK(tx.open(settings) == ESP_ERR_INVALID_ARG);
        CHECK(fake::state.calls == 0 && !tx.is_open());
    }
}
void tx_lifetime()
{
    fake::reset();
    RmtTxDriver tx;
    rmt_symbol_word_t input[2]{{111}, {222}};
    CHECK(tx.transmit(input, 2) == ESP_ERR_INVALID_STATE);
    CHECK(tx.open(config()) == ESP_OK && tx.enable() == ESP_OK);
    CHECK(tx.transmit(nullptr, 1) == ESP_ERR_INVALID_ARG);
    CHECK(tx.transmit(input, 0) == ESP_ERR_INVALID_ARG);
    CHECK(tx.transmit(input, 257) == ESP_ERR_INVALID_ARG);
    CHECK(tx.transmit(input, 2, true) == ESP_OK && tx.pending());
    CHECK(fake::state.tx_data != input && fake::state.tx_count == 2);
    CHECK(fake::state.transmit.flags.queue_nonblocking && fake::state.transmit.flags.eot_level);
    CHECK(fake::state.transmit.loop_count == 0);
    input[0].val = 999;
    CHECK(fake::state.tx_data[0].val == 111);
    CHECK(tx.wait_done(-2) == ESP_ERR_INVALID_ARG);
    CHECK(tx.wait_done(23) == ESP_ERR_TIMEOUT && tx.pending());
    CHECK(fake::state.wait_ms == 23);
    CHECK(tx.transmit(input, 2) == ESP_ERR_INVALID_STATE);
    CHECK(fake::state.tx_data[0].val == 111);
    fake::state.completed = true;
    CHECK(tx.wait_done(-1) == ESP_OK && !tx.pending());
    CHECK(fake::state.wait_ms == -1);
    CHECK(tx.transmit(input, 2) == ESP_OK && fake::state.tx_data[0].val == 999);
    CHECK(tx.disable() == ESP_OK && tx.pending());
    CHECK(tx.enable() == ESP_OK);
    CHECK(tx.transmit(input, 2) == ESP_ERR_INVALID_STATE);
    CHECK(tx.wait_done() == ESP_OK);
    fake::fail(fake::Operation::Transmit);
    CHECK(tx.transmit(input, 2) == ESP_FAIL && !tx.pending());
    CHECK(tx.transmit(input, 2) == ESP_OK);
    CHECK(tx.close() == ESP_OK && !tx.pending());
}
void recovery()
{
    fake::reset();
    {
        RmtTxDriver tx;
        fake::fail(fake::Operation::NewTx, ESP_ERR_NO_MEM);
        CHECK(tx.open(config()) == ESP_ERR_NO_MEM && !tx.is_open());
        fake::fail(fake::Operation::Encoder, ESP_ERR_NO_MEM);
        CHECK(tx.open(config()) == ESP_ERR_NO_MEM && !tx.is_open());
        CHECK(fake::state.deleted_channels == 1);
        CHECK(tx.open(config()) == ESP_OK);
        fake::state.late_enable_failure = true;
        fake::fail(fake::Operation::Enable);
        CHECK(tx.enable() == ESP_FAIL && tx.state() == RmtState::RecoveryRequired);
        CHECK(tx.transmit(nullptr, 1) == ESP_ERR_INVALID_ARG);
        CHECK(tx.close() == ESP_OK);
    }
    fake::reset();
    {
        RmtTxDriver tx;
        CHECK(tx.open(config()) == ESP_OK && tx.enable() == ESP_OK);
        fake::fail(fake::Operation::Disable);
        CHECK(tx.close() == ESP_FAIL && tx.state() == RmtState::RecoveryRequired);
        CHECK(fake::state.deletion_attempts == 0);
        CHECK(tx.close() == ESP_OK);
    }
#if configSUPPORT_STATIC_ALLOCATION
    fake::reset();
    {
        RmtRxDriver rx;
        fake::state.fail_semaphore = true;
        CHECK(rx.open(config()) == ESP_ERR_NO_MEM && !rx.is_open());
        fake::state.fail_semaphore = false;
        fake::fail(fake::Operation::NewRx, ESP_ERR_NO_MEM);
        CHECK(rx.open(config()) == ESP_ERR_NO_MEM && !rx.is_open());
        CHECK(fake::state.deleted_semaphores == 1);
        fake::fail(fake::Operation::Register);
        CHECK(rx.open(config()) == ESP_FAIL && !rx.is_open());
        CHECK(fake::state.deleted_channels == 1 && fake::state.deleted_semaphores == 2);
        CHECK(rx.open(config()) == ESP_OK && rx.enable() == ESP_OK);
        fake::state.late_receive_failure = true;
        fake::fail(fake::Operation::Receive);
        CHECK(rx.start_receive(100, 5000000) == ESP_FAIL && rx.state() == RmtState::RecoveryRequired);
        CHECK(rx.start_receive(100, 5000000) == ESP_ERR_INVALID_STATE);
        CHECK(rx.close() == ESP_OK);
    }
#endif
}
#if configSUPPORT_STATIC_ALLOCATION
void reception()
{
    fake::reset();
    RmtRxDriver rx;
    rmt_symbol_word_t output[256]{{77}};
    std::size_t count = 99;
    auto settings = config(); settings.gpio = 34; settings.invert = true;
    CHECK(rx.open(settings) == ESP_OK);
    CHECK(fake::state.rx.gpio_num == 34 && fake::state.rx.flags.invert_in);
    CHECK(fake::state.rx.mem_block_symbols == SOC_RMT_MEM_WORDS_PER_CHANNEL);
    CHECK(rx.configure_carrier(nullptr) == ESP_OK && rx.enable() == ESP_OK);
    CHECK(rx.receive(output, 256, count) == ESP_ERR_INVALID_STATE);
    CHECK(rx.start_receive(0, 0) == ESP_ERR_INVALID_ARG);
    CHECK(rx.start_receive(50, 50) == ESP_ERR_INVALID_ARG);
    CHECK(rx.start_receive(100, 5000000) == ESP_OK);
    CHECK(fake::state.receive.signal_range_min_ns == 100 && fake::state.receive.signal_range_max_ns == 5000000);
    CHECK(!fake::state.receive.flags.en_partial_rx && fake::state.rx_capacity == 256);
    CHECK(reinterpret_cast<std::uintptr_t>(fake::state.rx_data) % 128 == 0);
    CHECK(rx.start_receive(100, 5000000) == ESP_ERR_INVALID_STATE);
    CHECK(rx.disable() == ESP_ERR_INVALID_STATE);
    CHECK(rx.receive(output, 256, count, -2) == ESP_ERR_INVALID_ARG);
    CHECK(rx.receive(output, 256, count, 1) == ESP_ERR_TIMEOUT);
    CHECK(fake::state.wait_ticks == 1 && count == 99 && output[0].val == 77);
    CHECK(rx.receive(output, 256, count, std::numeric_limits<int>::max()) == ESP_ERR_TIMEOUT);
    CHECK(fake::state.wait_ticks == 214748365u);
    CHECK(rx.receive(output, 256, count, -1) == ESP_ERR_TIMEOUT && fake::state.wait_ticks == portMAX_DELAY);
    CHECK(!fake::complete(3, false));
    CHECK(rx.receive(output, 256, count) == ESP_ERR_TIMEOUT); // Partial callbacks never publish a buffer still in use.
    fake::state.woken = true;
    CHECK(fake::complete(3));
    CHECK(rx.start_receive(100, 5000000) == ESP_ERR_INVALID_STATE);
    CHECK(rx.receive(output, 2, count) == ESP_ERR_INVALID_SIZE && count == 3 && output[0].val == 77);
    CHECK(rx.receive(output, 256, count) == ESP_OK && count == 3);
    CHECK(output[0].val == 10 && output[2].val == 12);
    CHECK(rx.start_receive(0, 5000000) == ESP_OK);
    fake::complete(257);
    CHECK(rx.receive(output, 256, count) == ESP_ERR_INVALID_RESPONSE);
    CHECK(count == 3 && output[0].val == 10);
    CHECK(rx.start_receive(0, 5000000) == ESP_OK);
    fake::complete(2, true, true);
    CHECK(rx.receive(output, 256, count) == ESP_ERR_INVALID_RESPONSE);
    CHECK(rx.disable() == ESP_OK && rx.enable() == ESP_OK);
    CHECK(rx.start_receive(0, 5000000) == ESP_OK);
    fake::state.callback_before_delete = true;
    CHECK(rx.close() == ESP_OK);
    CHECK(fake::state.quiesced && fake::state.deleted_channels == 1 && fake::state.deleted_semaphores == 1);
    CHECK(rx.open(config()) == ESP_OK && rx.enable() == ESP_OK);
    CHECK(rx.start_receive(0, 5000000) == ESP_OK);
    CHECK(rx.receive(output, 256, count) == ESP_ERR_TIMEOUT); // No stale completion after cancel/reopen.
}
#endif
void death(const char* mode)
{
#if defined(_WIN32)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    fake::reset();
    std::puts("DESTRUCTOR_FAILURE_ARMED"); std::fflush(stdout);
    if (std::strcmp(mode, "tx_disable") == 0) {
        RmtTxDriver tx; CHECK(tx.open(config()) == ESP_OK && tx.enable() == ESP_OK);
        fake::fail(fake::Operation::Disable);
    } else if (std::strncmp(mode, "tx_delete", 9) == 0 || std::strcmp(mode, "tx_encoder") == 0) {
        RmtTxDriver tx; CHECK(tx.open(config()) == ESP_OK);
        const auto error = std::strstr(mode, "_state") ? ESP_ERR_INVALID_STATE : ESP_FAIL;
        fake::fail(std::strncmp(mode, "tx_delete", 9) == 0 ? fake::Operation::Delete : fake::Operation::DeleteEncoder, error);
        CHECK(tx.close() == error && tx.state() == RmtState::Faulted);
        const auto attempts = fake::state.deletion_attempts + fake::state.delete_encoder_attempts;
        CHECK(tx.close() == error); // Never retry a potentially freed SDK object.
        CHECK(attempts == fake::state.deletion_attempts + fake::state.delete_encoder_attempts);
        CHECK(tx.enable() == ESP_ERR_INVALID_STATE);
#if configSUPPORT_STATIC_ALLOCATION
    } else if (std::strcmp(mode, "rx_disable") == 0) {
        RmtRxDriver rx; CHECK(rx.open(config()) == ESP_OK && rx.enable() == ESP_OK);
        CHECK(rx.start_receive(0, 5000000) == ESP_OK);
        fake::fail(fake::Operation::Disable);
    } else if (std::strncmp(mode, "rx_delete", 9) == 0) {
        RmtRxDriver rx; CHECK(rx.open(config()) == ESP_OK);
        const auto error = std::strstr(mode, "_state") ? ESP_ERR_INVALID_STATE : ESP_FAIL;
        fake::fail(fake::Operation::Delete, error);
        CHECK(rx.close() == error && rx.state() == RmtState::Faulted);
        CHECK(fake::state.deleted_semaphores == 0);
        CHECK(rx.close() == error && fake::state.deletion_attempts == 1);
        CHECK(rx.enable() == ESP_ERR_INVALID_STATE);
#endif
    } else CHECK(false);
    CHECK(false); // Destruction must abort, never continue here.
}
#endif

int main(int argc, char** argv)
{
#if defined(_WIN32)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#if !SOC_RMT_SUPPORTED
    (void)argc; (void)argv;
    RmtTxDriver tx;
    RmtRxDriver rx;
    RmtChannelConfig settings;
    rmt_symbol_word_t symbol{};
    std::size_t count = 123;
    CHECK(tx.open(settings) == ESP_ERR_NOT_SUPPORTED && rx.open(settings) == ESP_ERR_NOT_SUPPORTED);
    CHECK(tx.enable() == ESP_ERR_NOT_SUPPORTED && rx.enable() == ESP_ERR_NOT_SUPPORTED);
    CHECK(tx.disable() == ESP_ERR_NOT_SUPPORTED && rx.disable() == ESP_ERR_NOT_SUPPORTED);
    CHECK(tx.transmit(&symbol, 1) == ESP_ERR_NOT_SUPPORTED && tx.wait_done() == ESP_ERR_NOT_SUPPORTED);
    CHECK(rx.start_receive(0, 1) == ESP_ERR_NOT_SUPPORTED);
    CHECK(rx.receive(&symbol, 1, count) == ESP_ERR_NOT_SUPPORTED && count == 123);
    CHECK(tx.configure_carrier(nullptr) == ESP_ERR_NOT_SUPPORTED && rx.configure_carrier(nullptr) == ESP_ERR_NOT_SUPPORTED);
    CHECK(tx.close() == ESP_OK && rx.close() == ESP_OK);
#elif !configSUPPORT_STATIC_ALLOCATION
    (void)argc; (void)argv;
    fake::reset();
    RmtRxDriver rx;
    CHECK(rx.open(config()) == ESP_ERR_NOT_SUPPORTED && fake::state.calls == 0);
    lifecycle(); tx_lifetime(); recovery();
#elif !SOC_RMT_SUPPORT_DMA
    (void)argc; (void)argv;
    fake::reset();
    auto settings = config(); settings.with_dma = true;
    RmtTxDriver tx; RmtRxDriver rx;
    CHECK(tx.open(settings) == ESP_ERR_NOT_SUPPORTED && rx.open(settings) == ESP_ERR_NOT_SUPPORTED);
    CHECK(fake::state.calls == 0);
    lifecycle(); tx_lifetime(); recovery(); reception();
#else
    CHECK(argc == 2);
    if (std::strcmp(argv[1], "lifecycle") == 0) lifecycle();
    else if (std::strcmp(argv[1], "tx") == 0) tx_lifetime();
    else if (std::strcmp(argv[1], "rx") == 0) reception();
    else if (std::strcmp(argv[1], "recovery") == 0) recovery();
    else if (std::strcmp(argv[1], "dma") == 0) {
        fake::reset();
        auto settings = config(); settings.with_dma = true; settings.memory_symbols = 256;
        { RmtTxDriver tx; CHECK(tx.open(settings) == ESP_OK && fake::state.tx.flags.with_dma); }
        fake::reset();
        { RmtRxDriver rx; CHECK(rx.open(settings) == ESP_OK && fake::state.rx.flags.with_dma); }
        fake::reset();
        fake::state.dma_capable = false;
        { RmtRxDriver rx; CHECK(rx.open(settings) == ESP_ERR_INVALID_ARG && fake::state.calls == 0); }
    }
    else death(argv[1]);
#endif
    std::puts("RMT contracts passed");
}

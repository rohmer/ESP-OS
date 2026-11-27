#include "PCNT/PcntDriver/PcntDriver.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#ifdef _WIN32
#include <crtdbg.h>
#include <windows.h>
#endif
#if SOC_PCNT_SUPPORTED
#include "Fake.h"
#endif

namespace {
using Counter = espos::drivers::PcntDriver;
unsigned checks = 0;
void check(bool condition, const char* expression, int line) {
    ++checks;
    if (!condition) { std::fprintf(stderr, "PCNT check failed at %d: %s\n", line, expression); std::exit(1); }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)
static_assert(!std::is_copy_constructible_v<Counter> && !std::is_move_constructible_v<Counter>);

#if SOC_PCNT_SUPPORTED
using Op = fake::Op;
void validation() {
    fake::reset();
    Counter counter;
    CHECK(Counter::supported() && !counter.is_open() && !counter.is_enabled() && !counter.is_running());
    CHECK(counter.state() == Counter::State::Closed && !counter.needs_recovery());
    CHECK(counter.close() == ESP_OK && counter.native_handle() == nullptr);
    CHECK(counter.enable() == ESP_ERR_INVALID_STATE && counter.disable() == ESP_ERR_INVALID_STATE);
    CHECK(counter.start() == ESP_ERR_INVALID_STATE && counter.stop() == ESP_ERR_INVALID_STATE);
    int count = 17;
    CHECK(counter.get_count(count) == ESP_ERR_INVALID_STATE && count == 17);
    CHECK(counter.clear_count() == ESP_ERR_INVALID_STATE);
    Counter::ChannelId index = 99;
    CHECK(counter.add_channel({}, index) == ESP_ERR_INVALID_STATE && index == 99);
    CHECK(counter.remove_channel(0) == ESP_ERR_INVALID_STATE);
    CHECK(counter.set_glitch_filter(0) == ESP_ERR_INVALID_STATE);
    CHECK(counter.register_watch_callback(nullptr) == ESP_ERR_INVALID_STATE);
    CHECK(counter.add_watch_point(0) == ESP_ERR_INVALID_STATE && counter.remove_watch_point(0) == ESP_ERR_INVALID_STATE);
    CHECK(counter.channel_count() == 0 && counter.watch_point_count() == 0);
    CHECK(counter.native_channel(0) == nullptr && counter.native_channel(99) == nullptr);
    CHECK(fake::recorded_count() == 0);
    Counter::Config config;
    config.low_limit = 0; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG); config.low_limit = -100;
    config.high_limit = 0; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG); config.high_limit = 100;
    config.group_id = -1; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG); config.group_id = 0;
    config.interrupt_priority = -1; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG);
    config.interrupt_priority = 4; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG);
    CHECK(fake::calls(Op::Create) == 0);
    config.interrupt_priority = 2; config.clock_source = 23;
    fake::fail_next(Op::Create, ESP_ERR_NO_MEM);
    CHECK(counter.open(config) == ESP_ERR_NO_MEM && !counter.is_open());
    config.low_limit = -32769; CHECK(counter.open(config) == ESP_ERR_INVALID_ARG && !counter.is_open());
    config.low_limit = -100;
    CHECK(counter.open(config) == ESP_OK);
    CHECK(fake::config().low_limit == -100 && fake::config().high_limit == 100);
    CHECK(fake::config().intr_priority == 2 && fake::config().clk_src == 23 && !fake::config().flags.accum_count);
    const auto owner = counter.native_handle();
    CHECK(counter.open(config) == ESP_ERR_INVALID_STATE && counter.native_handle() == owner);
    {
        Counter second;
        CHECK(second.open() == ESP_ERR_NOT_FOUND && !second.is_open());
        CHECK(second.close() == ESP_OK && counter.native_handle() == owner && fake::allocated());
    }
    CHECK(counter.close() == ESP_OK && !fake::allocated());
}

void channels() {
    fake::reset(); Counter counter; CHECK(counter.open() == ESP_OK);
    Counter::ChannelConfig config;
    Counter::ChannelId index = 99;
    config.edge_gpio = -2; CHECK(counter.add_channel(config, index) == ESP_ERR_INVALID_ARG && index == 99);
    config.edge_gpio = 4; config.level_gpio = -2; CHECK(counter.add_channel(config, index) == ESP_ERR_INVALID_ARG);
    config.level_gpio = -1; config.rising_action = static_cast<pcnt_channel_edge_action_t>(99);
    CHECK(counter.add_channel(config, index) == ESP_ERR_INVALID_ARG);
    config.rising_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE; config.low_action = static_cast<pcnt_channel_level_action_t>(99);
    CHECK(counter.add_channel(config, index) == ESP_ERR_INVALID_ARG && fake::calls(Op::ChannelCreate) == 0);
    config.low_action = PCNT_CHANNEL_LEVEL_ACTION_INVERSE;
    fake::fail_next(Op::ChannelCreate, ESP_ERR_NO_MEM); CHECK(counter.add_channel(config, index) == ESP_ERR_NO_MEM && index == 99);
    fake::fail_next(Op::Edge); CHECK(counter.add_channel(config, index) == ESP_FAIL && index == 99);
    CHECK(counter.channel_count() == 0 && fake::live_channels() == 0 && !counter.needs_recovery());
    fake::fail_next(Op::Level); CHECK(counter.add_channel(config, index) == ESP_FAIL && index == 99);
    CHECK(counter.channel_count() == 0 && fake::live_channels() == 0);
    config.invert_edge = true; config.invert_level = true; config.virtual_edge_high = true; config.virtual_level_high = true;
    CHECK(counter.add_channel(config, index) == ESP_OK && index == 0);
    const auto saved = counter.native_channel(index);
    CHECK(saved && counter.channel_count() == 1);
    const auto native = fake::channel_config(0);
    CHECK(native.edge_gpio_num == 4 && native.level_gpio_num == -1);
    CHECK(native.flags.invert_edge_input && native.flags.invert_level_input && native.flags.virt_edge_io_level && native.flags.virt_level_io_level);
    Counter::ChannelId second = 99; CHECK(counter.add_channel(config, second) == ESP_OK && second == 1);
    Counter::ChannelId unavailable = 99;
    CHECK(counter.add_channel(config, unavailable) == ESP_ERR_NOT_FOUND && unavailable == 99);
    CHECK(counter.channel_count() == 2 && counter.native_channel(index) == saved);
    CHECK(counter.remove_channel(99) == ESP_ERR_INVALID_ARG);
    CHECK(counter.remove_channel(index) == ESP_OK && !counter.native_channel(index));
    CHECK(counter.remove_channel(index) == ESP_ERR_INVALID_ARG);
    CHECK(counter.add_channel(config, index) == ESP_OK && index == 0);
    CHECK(counter.enable() == ESP_OK);
    CHECK(counter.add_channel(config, unavailable) == ESP_ERR_INVALID_STATE && counter.remove_channel(index) == ESP_ERR_INVALID_STATE);
    CHECK(counter.set_glitch_filter(100) == ESP_ERR_INVALID_STATE && counter.register_watch_callback(nullptr) == ESP_ERR_INVALID_STATE);
    CHECK(counter.disable() == ESP_OK);
    CHECK(counter.close() == ESP_OK && fake::live_channels() == 0);
    // Software's fixed slot limit and SDK resource limit are independent.
    fake::reset(); fake::channel_capacity(4); CHECK(counter.open() == ESP_OK);
    for (unsigned n = 0; n < 4; ++n) CHECK(counter.add_channel(config, index) == ESP_OK && index == n);
    const auto creates = fake::calls(Op::ChannelCreate);
    CHECK(counter.add_channel(config, index) == ESP_ERR_NOT_FOUND && fake::calls(Op::ChannelCreate) == creates);
    CHECK(counter.close() == ESP_OK);
}

void counting() {
    fake::reset(); Counter counter; CHECK(counter.open() == ESP_OK);
    Counter::ChannelConfig config; config.edge_gpio = 4;
    Counter::ChannelId channel;
    CHECK(counter.add_channel(config, channel) == ESP_OK);
    CHECK(counter.start() == ESP_ERR_INVALID_STATE);
    CHECK(counter.enable() == ESP_OK && counter.is_enabled() && !counter.is_running());
    fake::pulse(4, true); int count = 71; CHECK(counter.get_count(count) == ESP_OK && count == 0);
    CHECK(counter.start() == ESP_OK && counter.is_running());
    CHECK(counter.start() == ESP_ERR_INVALID_STATE && counter.enable() == ESP_ERR_INVALID_STATE);
    CHECK(counter.disable() == ESP_ERR_INVALID_STATE);
    fake::pulse(4, true); fake::pulse(4, false); fake::pulse(4, true); fake::pulse(5, true);
    CHECK(counter.get_count(count) == ESP_OK && count == 2);
    fake::fail_next(Op::Read); count = 88; CHECK(counter.get_count(count) == ESP_FAIL && count == 88);
    fake::fail_next(Op::Clear); CHECK(counter.clear_count() == ESP_FAIL);
    CHECK(counter.get_count(count) == ESP_OK && count == 2);
    CHECK(counter.clear_count() == ESP_OK && counter.get_count(count) == ESP_OK && count == 0);
    CHECK(counter.stop() == ESP_OK && !counter.is_running() && counter.is_enabled());
    CHECK(counter.stop() == ESP_ERR_INVALID_STATE);
    fake::pulse(4, true); CHECK(counter.get_count(count) == ESP_OK && count == 0);
    CHECK(counter.disable() == ESP_OK && counter.state() == Counter::State::Initialized);
    CHECK(counter.set_glitch_filter(1000) == ESP_OK && fake::filter_ns() == 1000);
    CHECK(counter.set_glitch_filter(20000) == ESP_ERR_INVALID_ARG && fake::filter_ns() == 1000);
    const auto filter_calls = fake::calls(Op::Filter);
    CHECK(counter.set_glitch_filter(Counter::max_filter_ns + 1) == ESP_ERR_INVALID_ARG);
    CHECK(counter.set_glitch_filter(53'687'092) == ESP_ERR_INVALID_ARG);
    CHECK(counter.set_glitch_filter(UINT32_MAX) == ESP_ERR_INVALID_ARG);
    CHECK(fake::calls(Op::Filter) == filter_calls && fake::filter_ns() == 1000);
    CHECK(counter.set_glitch_filter(0) == ESP_OK && fake::filter_ns() == 0);
    CHECK(counter.close() == ESP_OK);
    // Two channels decode four counts per quadrature cycle. A leads B = +4;
    // the reverse phase order gives -4 without any software edge callback.
    fake::reset(); CHECK(counter.open() == ESP_OK);
    config = {}; config.edge_gpio = 4; config.level_gpio = 5;
    config.rising_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE; config.falling_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
    config.high_action = PCNT_CHANNEL_LEVEL_ACTION_KEEP; config.low_action = PCNT_CHANNEL_LEVEL_ACTION_INVERSE;
    CHECK(counter.add_channel(config, channel) == ESP_OK);
    config.edge_gpio = 5; config.level_gpio = 4;
    config.rising_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE; config.falling_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
    CHECK(counter.add_channel(config, channel) == ESP_OK);
    CHECK(counter.enable() == ESP_OK && counter.start() == ESP_OK);
    fake::pulse(4, true, false); fake::pulse(5, true, true); fake::pulse(4, false, true); fake::pulse(5, false, false);
    CHECK(counter.get_count(count) == ESP_OK && count == 4);
    CHECK(counter.clear_count() == ESP_OK);
    fake::pulse(5, true, false); fake::pulse(4, true, true); fake::pulse(5, false, true); fake::pulse(4, false, false);
    CHECK(counter.get_count(count) == ESP_OK && count == -4);
    const auto before = fake::recorded_count();
    CHECK(counter.close() == ESP_OK && !counter.is_open());
    CHECK(fake::recorded(before) == Op::Stop && fake::recorded(before + 1) == Op::Disable);
    CHECK(fake::recorded(before + 2) == Op::ChannelDelete && fake::recorded(before + 3) == Op::ChannelDelete);
    CHECK(fake::recorded(before + 4) == Op::Delete);
}

struct Context { int calls = 0; int value = 0; };
bool callback(pcnt_unit_handle_t unit, const pcnt_watch_event_data_t* event, void* data) {
    CHECK(unit && event && data);
    auto& context = *static_cast<Context*>(data); ++context.calls; context.value = event->watch_point_value; return true;
}
void watches() {
    fake::reset(); Context context; Counter counter;
    Counter::Config config; config.low_limit = -3; config.high_limit = 3; config.accumulate_count = true;
    CHECK(counter.open(config) == ESP_OK && fake::config().flags.accum_count);
    CHECK(counter.watch_point_count() == 2 && fake::calls(Op::Clear) == 1);
    CHECK(counter.remove_watch_point(-3) == ESP_ERR_INVALID_STATE && counter.remove_watch_point(3) == ESP_ERR_INVALID_STATE);
    CHECK(counter.add_watch_point(3) == ESP_ERR_INVALID_STATE && counter.add_watch_point(4) == ESP_ERR_INVALID_ARG);
    CHECK(counter.remove_watch_point(2) == ESP_ERR_INVALID_ARG);
    CHECK(counter.add_watch_point(1) == ESP_OK && counter.add_watch_point(0) == ESP_OK && counter.add_watch_point(-1) == ESP_OK);
    CHECK(counter.add_watch_point(2) == ESP_ERR_NOT_FOUND && counter.watch_point_count() == 5);
    CHECK(counter.remove_watch_point(-1) == ESP_OK && counter.watch_point_count() == 4);
    CHECK(counter.add_watch_point(2) == ESP_OK && counter.clear_count() == ESP_OK);
    CHECK(counter.register_watch_callback(callback, &context) == ESP_OK);
    Counter::ChannelConfig input; input.edge_gpio = 4;
    input.falling_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
    Counter::ChannelId channel;
    CHECK(counter.add_channel(input, channel) == ESP_OK);
    CHECK(counter.enable() == ESP_OK && counter.start() == ESP_OK);
    CHECK(counter.add_watch_point(-2) == ESP_ERR_INVALID_STATE && counter.remove_watch_point(1) == ESP_ERR_INVALID_STATE);
    for (int n = 0; n < 8; ++n) fake::pulse(4, true);
    int count = 0; CHECK(counter.get_count(count) == ESP_OK && count == 8);
    CHECK(context.calls == 8 && context.value == 2);
    CHECK(counter.stop() == ESP_OK && counter.disable() == ESP_OK);
    // Disabling does not join an in-flight ISR on another core. Freeze callback
    // and context pairing after any enable attempt; close/reopen before changes.
    CHECK(counter.register_watch_callback(nullptr) == ESP_ERR_INVALID_STATE);
    CHECK(counter.register_watch_callback(callback, &context) == ESP_ERR_INVALID_STATE);
    CHECK(counter.close() == ESP_OK);
    CHECK(counter.open(config) == ESP_OK && counter.add_channel(input, channel) == ESP_OK);
    CHECK(counter.register_watch_callback(callback, &context) == ESP_OK);
    // Null before enabling removes the handler but must preserve accumulation.
    CHECK(counter.register_watch_callback(nullptr) == ESP_OK && counter.clear_count() == ESP_OK);
    CHECK(counter.enable() == ESP_OK && counter.start() == ESP_OK);
    for (int n = 0; n < 8; ++n) fake::pulse(4, true);
    CHECK(counter.get_count(count) == ESP_OK && count == 8 && context.calls == 8);
    CHECK(counter.clear_count() == ESP_OK && counter.get_count(count) == ESP_OK && count == 0);
    for (int n = 0; n < 8; ++n) fake::pulse(4, false);
    CHECK(counter.get_count(count) == ESP_OK && count == -8 && context.calls == 8);
    CHECK(counter.clear_count() == ESP_OK);
    CHECK(counter.stop() == ESP_OK && counter.disable() == ESP_OK);
    CHECK(counter.close() == ESP_OK);
    CHECK(counter.open(config) == ESP_OK && counter.add_watch_point(1) == ESP_OK);
    CHECK(counter.register_watch_callback(callback, &context) == ESP_OK);
    CHECK(counter.enable() == ESP_OK && fake::fire_watch(1) && context.value == 1);
    CHECK(counter.close() == ESP_OK && !fake::fire_watch(1));
    // Fixed bookkeeping bounds must hold even on a fake/future SDK with more
    // hardware points than today's chips; failures cannot erase owned entries.
    fake::reset(); fake::watch_capacity(8); CHECK(counter.open() == ESP_OK);
    for (int n = 0; n < 8; ++n) CHECK(counter.add_watch_point(n) == ESP_OK);
    const auto adds = fake::calls(Op::WatchAdd);
    CHECK(counter.add_watch_point(9) == ESP_ERR_NOT_FOUND && fake::calls(Op::WatchAdd) == adds);
    CHECK(counter.close() == ESP_OK);
}

void recovery() {
    // Both pre-mutation and late state-transition failures retain ownership and
    // can be closed safely. Calls on a poisoned unit cannot keep using it.
    for (const auto operation : {Op::Enable, Op::Start, Op::Stop, Op::Disable}) {
        for (const bool mutate : {false, true}) {
            fake::reset(); Counter counter; CHECK(counter.open() == ESP_OK);
            if (operation != Op::Enable) CHECK(counter.enable() == ESP_OK);
            if (operation == Op::Stop) CHECK(counter.start() == ESP_OK);
            fake::fail_next(operation, ESP_FAIL, mutate);
            const auto error = operation == Op::Enable ? counter.enable() : operation == Op::Start ? counter.start() : operation == Op::Stop ? counter.stop() : counter.disable();
            CHECK(error == ESP_FAIL && counter.is_open() && counter.needs_recovery());
            int count = 17; CHECK(counter.get_count(count) == ESP_ERR_INVALID_STATE && count == 17);
            CHECK(counter.clear_count() == ESP_ERR_INVALID_STATE && counter.enable() == ESP_ERR_INVALID_STATE);
            CHECK(counter.register_watch_callback(nullptr) == ESP_ERR_INVALID_STATE);
            CHECK(counter.close() == ESP_OK && !counter.is_open() && !fake::allocated());
        }
    }
    for (const auto operation : {Op::Stop, Op::Disable, Op::ChannelDelete, Op::WatchRemove}) {
        fake::reset(); Counter counter; CHECK(counter.open() == ESP_OK);
        Counter::ChannelId channel; CHECK(counter.add_channel({}, channel) == ESP_OK);
        CHECK(counter.add_watch_point(0) == ESP_OK && counter.enable() == ESP_OK && counter.start() == ESP_OK);
        const auto owner = counter.native_handle();
        fake::fail_next(operation);
        CHECK(counter.close() == ESP_FAIL && counter.needs_recovery() && counter.native_handle() == owner && fake::allocated());
        CHECK(counter.close() == ESP_OK && !fake::allocated() && fake::live_channels() == 0);
    }
    fake::reset(); Counter counter; CHECK(counter.open() == ESP_OK);
    Counter::ChannelId channel = 99;
    fake::fail_next(Op::Level); fake::fail_next(Op::ChannelDelete);
    CHECK(counter.add_channel({}, channel) == ESP_FAIL && channel == 99);
    CHECK(counter.needs_recovery() && counter.channel_count() == 1 && fake::live_channels() == 1);
    CHECK(counter.close() == ESP_OK && !fake::allocated());
    for (const auto operation : {Op::WatchAdd, Op::Clear}) {
        fake::reset(); Counter::Config config; config.accumulate_count = true;
        fake::fail_next(operation, ESP_FAIL, false, operation == Op::WatchAdd ? 2u : 1u);
        CHECK(counter.open(config) == ESP_FAIL && !counter.is_open() && !fake::allocated());
    }
    fake::reset(); Counter::Config config; config.accumulate_count = true;
    fake::fail_next(Op::WatchAdd, ESP_FAIL, false, 2); fake::fail_next(Op::WatchRemove);
    CHECK(counter.open(config) == ESP_FAIL && counter.is_open() && counter.needs_recovery());
    CHECK(counter.watch_point_count() == 1 && counter.close() == ESP_OK);
    fake::reset(); CHECK(counter.open() == ESP_OK);
    CHECK(counter.add_watch_point(0) == ESP_OK); fake::fail_next(Op::WatchRemove);
    CHECK(counter.remove_watch_point(0) == ESP_FAIL && counter.watch_point_count() == 1 && counter.needs_recovery());
    CHECK(counter.close() == ESP_OK);
    fake::reset(); CHECK(counter.open() == ESP_OK); CHECK(counter.add_channel({}, channel) == ESP_OK);
    fake::fail_next(Op::ChannelDelete);
    CHECK(counter.remove_channel(channel) == ESP_FAIL && counter.channel_count() == 1 && counter.needs_recovery());
    CHECK(counter.close() == ESP_OK);
    fake::reset(); CHECK(counter.open() == ESP_OK);
    fake::fail_next(Op::Callback); CHECK(counter.register_watch_callback(nullptr) == ESP_FAIL && !counter.needs_recovery());
    fake::fail_next(Op::Filter); CHECK(counter.set_glitch_filter(100) == ESP_FAIL && !counter.needs_recovery());
    CHECK(counter.close() == ESP_OK);
}

void destructor_failure(const char* mode) {
    fake::reset();
    {
        Counter counter; CHECK(counter.open() == ESP_OK);
        Counter::ChannelId channel; CHECK(counter.add_channel({}, channel) == ESP_OK);
        CHECK(counter.add_watch_point(0) == ESP_OK && counter.enable() == ESP_OK && counter.start() == ESP_OK);
        Op operation = Op::Delete;
        if (!std::strcmp(mode, "destructor_stop")) operation = Op::Stop;
        if (!std::strcmp(mode, "destructor_disable")) operation = Op::Disable;
        if (!std::strcmp(mode, "destructor_channel")) operation = Op::ChannelDelete;
        if (!std::strcmp(mode, "destructor_watch")) operation = Op::WatchRemove;
        fake::fail_next(operation);
        if (operation == Op::Delete) {
            CHECK(counter.close() == ESP_FAIL && counter.is_quarantined());
            const auto calls = fake::recorded_count();
            CHECK(counter.close() == ESP_FAIL && fake::recorded_count() == calls);
            CHECK(counter.is_open() && fake::allocated());
        }
        std::puts("PCNT_DESTRUCTOR_FAILURE_ARMED"); std::fflush(stdout);
    }
    std::exit(1);
}
#else
void unsupported() {
    Counter counter; CHECK(!Counter::supported());
    CHECK(counter.open() == ESP_ERR_NOT_SUPPORTED && counter.close() == ESP_OK);
    CHECK(counter.enable() == ESP_ERR_NOT_SUPPORTED && counter.disable() == ESP_ERR_NOT_SUPPORTED);
    CHECK(counter.start() == ESP_ERR_NOT_SUPPORTED && counter.stop() == ESP_ERR_NOT_SUPPORTED);
    CHECK(counter.clear_count() == ESP_ERR_NOT_SUPPORTED);
    int count = 42; CHECK(counter.get_count(count) == ESP_ERR_NOT_SUPPORTED && count == 42);
    Counter::ChannelId channel = 99;
    CHECK(counter.add_channel({}, channel) == ESP_ERR_NOT_SUPPORTED && channel == 99);
    CHECK(counter.remove_channel(0) == ESP_ERR_NOT_SUPPORTED);
    CHECK(counter.add_watch_point(0) == ESP_ERR_NOT_SUPPORTED && counter.remove_watch_point(0) == ESP_ERR_NOT_SUPPORTED);
    CHECK(counter.register_watch_callback(nullptr) == ESP_ERR_NOT_SUPPORTED && counter.set_glitch_filter(100) == ESP_ERR_NOT_SUPPORTED);
    CHECK(counter.state() == Counter::State::Closed && !counter.is_open() && !counter.is_enabled() && !counter.is_running() && !counter.needs_recovery());
    CHECK(counter.native_handle() == nullptr && counter.native_channel(0) == nullptr && counter.channel_count() == 0 && counter.watch_point_count() == 0);
}
#endif
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
#if SOC_PCNT_SUPPORTED
    const auto* mode = argc > 1 ? argv[1] : "all";
    if (!std::strncmp(mode, "destructor_", 11)) destructor_failure(mode);
    if (!std::strcmp(mode, "validation") || !std::strcmp(mode, "all")) validation();
    if (!std::strcmp(mode, "channels") || !std::strcmp(mode, "all")) channels();
    if (!std::strcmp(mode, "counting") || !std::strcmp(mode, "all")) counting();
    if (!std::strcmp(mode, "watches") || !std::strcmp(mode, "all")) watches();
    if (!std::strcmp(mode, "recovery") || !std::strcmp(mode, "all")) recovery();
#else
    (void)argc; (void)argv; unsupported();
#endif
    CHECK(checks != 0);
    std::printf("PCNT: %u checks passed\n", checks); return 0;
}

#include "GPTimer/GpTimerDriver/GpTimerDriver.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#ifdef _WIN32
#include <crtdbg.h>
#include <windows.h>
#endif

#if SOC_GPTIMER_SUPPORTED
#include "Fake.h"
#endif

namespace {
using Timer = espos::drivers::GpTimerDriver;
unsigned checks = 0;
void check(bool result, const char* expression, int line) {
    ++checks;
    if (!result) {
        std::fprintf(stderr, "GPTimer check failed at %d: %s\n", line, expression);
        std::exit(1);
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)
static_assert(!std::is_copy_constructible_v<Timer>);
static_assert(!std::is_move_constructible_v<Timer>);

#if SOC_GPTIMER_SUPPORTED
using Op = fake::Operation;
void closed_and_validation() {
    fake::reset();
    Timer timer;
    CHECK(Timer::supported());
    CHECK(!timer.is_open() && !timer.is_enabled() && !timer.is_running() && !timer.needs_recovery());
    CHECK(timer.close() == ESP_OK);
    CHECK(timer.native_handle() == nullptr);
    CHECK(timer.enable() == ESP_ERR_INVALID_STATE);
    CHECK(timer.disable() == ESP_ERR_INVALID_STATE);
    CHECK(timer.start() == ESP_ERR_INVALID_STATE);
    CHECK(timer.stop() == ESP_ERR_INVALID_STATE);
    CHECK(timer.set_alarm({1, 0, false}) == ESP_ERR_INVALID_STATE);
    CHECK(timer.clear_alarm() == ESP_ERR_INVALID_STATE);
    CHECK(timer.register_alarm_callback(nullptr) == ESP_ERR_INVALID_STATE);
    CHECK(timer.set_raw_count(1) == ESP_ERR_INVALID_STATE);
    std::uint64_t count = 31; std::uint32_t resolution = 42;
    CHECK(timer.get_raw_count(count) == ESP_ERR_INVALID_STATE && count == 31);
    CHECK(timer.get_captured_count(count) == ESP_ERR_INVALID_STATE && count == 31);
    CHECK(timer.get_resolution(resolution) == ESP_ERR_INVALID_STATE && resolution == 42);
    CHECK(fake::recorded_count() == 0);
    Timer::Config config;
    config.resolution_hz = 0; CHECK(timer.open(config) == ESP_ERR_INVALID_ARG);
    config.resolution_hz = 1'000'000;
    config.interrupt_priority = -1; CHECK(timer.open(config) == ESP_ERR_INVALID_ARG);
    config.interrupt_priority = 4; CHECK(timer.open(config) == ESP_ERR_INVALID_ARG);
    config.interrupt_priority = 0;
    config.direction = static_cast<gptimer_count_direction_t>(123);
    CHECK(timer.open(config) == ESP_ERR_INVALID_ARG);
    CHECK(fake::calls(Op::Create) == 0);
    fake::fail_next(Op::Create, ESP_ERR_NO_MEM);
    CHECK(timer.open() == ESP_ERR_NO_MEM);
    CHECK(!timer.is_open() && timer.state() == Timer::State::Closed && !fake::allocated());
    CHECK(timer.open() == ESP_OK);
    CHECK(timer.open() == ESP_ERR_INVALID_STATE && fake::calls(Op::Create) == 2);
    CHECK(timer.close() == ESP_OK && !fake::allocated());
    {
        Timer first, second;
        CHECK(first.open() == ESP_OK);
        const auto owner = first.native_handle();
        CHECK(second.open() == ESP_ERR_NOT_FOUND && !second.is_open());
        CHECK(second.close() == ESP_OK && first.native_handle() == owner && fake::allocated());
        CHECK(first.close() == ESP_OK);
    }
}

struct CallbackData { unsigned count = 0; std::uint64_t last_alarm = 0; bool wake = true; };
bool callback(gptimer_handle_t handle, const gptimer_alarm_event_data_t* event, void* context) {
    auto& data = *static_cast<CallbackData*>(context);
    CHECK(handle != nullptr && event != nullptr);
    ++data.count; data.last_alarm = event->alarm_value;
    return data.wake;
}

void lifecycle_and_alarms() {
    fake::reset();
    CallbackData context;
    Timer timer;
    Timer::Config config;
    config.clock_source = GPTIMER_CLK_SRC_TEST; config.direction = GPTIMER_COUNT_DOWN;
    config.resolution_hz = 20'000; config.interrupt_priority = 2;
    config.shared_interrupt = true; config.allow_power_down = true;
    CHECK(timer.open(config) == ESP_OK);
    CHECK(timer.state() == Timer::State::Initialized);
    CHECK(fake::config().clk_src == config.clock_source && fake::config().direction == config.direction);
    CHECK(fake::config().resolution_hz == 20'000 && fake::config().intr_priority == 2);
    CHECK(fake::config().flags.intr_shared && fake::config().flags.allow_pd);
    CHECK(timer.register_alarm_callback(callback, &context) == ESP_OK);
    CHECK(timer.set_alarm({0, 100, true}) == ESP_OK);
    CHECK(fake::alarm().alarm_count == 0 && fake::alarm().reload_count == 100 && fake::alarm().flags.auto_reload_on_alarm);
    CHECK(timer.set_raw_count(100) == ESP_OK);
    std::uint64_t count = 0; std::uint32_t resolution = 0;
    CHECK(timer.get_raw_count(count) == ESP_OK && count == 100);
    CHECK(timer.get_captured_count(count) == ESP_OK && count == 100);
    CHECK(timer.get_resolution(resolution) == ESP_OK && resolution == 20'000);
    CHECK(timer.set_raw_count(200) == ESP_OK);
    CHECK(timer.get_captured_count(count) == ESP_OK && count == 100);
    CHECK(timer.get_raw_count(count) == ESP_OK && count == 200);
    CHECK(timer.get_captured_count(count) == ESP_OK && count == 200);
    CHECK(timer.set_raw_count(100) == ESP_OK);
    CHECK(timer.start() == ESP_ERR_INVALID_STATE);
    CHECK(timer.enable() == ESP_OK && timer.is_enabled() && !timer.is_running());
    CHECK(timer.enable() == ESP_ERR_INVALID_STATE);
    CHECK(timer.register_alarm_callback(nullptr) == ESP_ERR_INVALID_STATE);
    CHECK(timer.start() == ESP_OK && timer.is_running());
    CHECK(timer.disable() == ESP_ERR_INVALID_STATE && timer.is_running());
    CHECK(timer.start() == ESP_ERR_INVALID_STATE);
    CHECK(fake::fire() && context.count == 1 && context.last_alarm == 0);
    context.wake = false;
    CHECK(!fake::fire() && context.count == 2);
    CHECK(timer.get_raw_count(count) == ESP_OK && count == 100);
    const auto alarms_before = fake::calls(Op::Alarm);
    CHECK(timer.set_alarm({42, 42, true}) == ESP_ERR_INVALID_ARG);
    CHECK(fake::calls(Op::Alarm) == alarms_before);
    CHECK(timer.set_alarm({55, 55, false}) == ESP_OK);
    CHECK(!fake::fire() && context.count == 3 && context.last_alarm == 55);
    CHECK(!fake::fire() && context.count == 3); // one shot does not rearm itself
    CHECK(timer.clear_alarm() == ESP_OK && !fake::alarm_enabled());
    CHECK(timer.stop() == ESP_OK && !timer.is_running() && timer.is_enabled());
    CHECK(timer.stop() == ESP_ERR_INVALID_STATE);
    CHECK(timer.disable() == ESP_OK && timer.state() == Timer::State::Initialized);
    CHECK(timer.register_alarm_callback(nullptr) == ESP_OK);
    CHECK(timer.enable() == ESP_OK && timer.start() == ESP_OK);
    const auto before = fake::recorded_count();
    CHECK(timer.close() == ESP_OK);
    CHECK(fake::recorded_count() == before + 3);
    CHECK(fake::recorded(before) == Op::Stop && fake::recorded(before + 1) == Op::Disable && fake::recorded(before + 2) == Op::Delete);
    CHECK(!timer.is_open() && timer.state() == Timer::State::Closed && !fake::allocated());
    CHECK(timer.close() == ESP_OK);
}

void transition_failures() {
    for (bool partial : {false, true}) {
        for (Op operation : {Op::Enable, Op::Disable, Op::Start, Op::Stop}) {
            fake::reset();
            Timer timer;
            CHECK(timer.open() == ESP_OK);
            if (operation != Op::Enable) CHECK(timer.enable() == ESP_OK);
            if (operation == Op::Stop) CHECK(timer.start() == ESP_OK);
            const auto handle = timer.native_handle();
            fake::fail_next(operation, ESP_FAIL, partial);
            esp_err_t result = ESP_OK;
            if (operation == Op::Enable) result = timer.enable();
            if (operation == Op::Disable) result = timer.disable();
            if (operation == Op::Start) result = timer.start();
            if (operation == Op::Stop) result = timer.stop();
            CHECK(result == ESP_FAIL && timer.needs_recovery() && timer.native_handle() == handle);
            CHECK(timer.start() == ESP_ERR_INVALID_STATE && timer.enable() == ESP_ERR_INVALID_STATE);
            CHECK(timer.set_raw_count(55) == ESP_ERR_INVALID_STATE);
            CHECK(timer.set_alarm({55, 0, false}) == ESP_ERR_INVALID_STATE);
            CHECK(timer.close() == ESP_OK && !fake::allocated());
        }
    }
}

void operation_errors() {
    fake::reset();
    Timer timer;
    CHECK(timer.open() == ESP_OK);
    fake::fail_next(Op::Callback);
    CHECK(timer.register_alarm_callback(callback) == ESP_FAIL);
    CHECK(timer.state() == Timer::State::Initialized);
    fake::fail_next(Op::Alarm);
    CHECK(timer.set_alarm({1, 0, true}) == ESP_FAIL && !timer.needs_recovery());
    fake::fail_next(Op::SetCount);
    CHECK(timer.set_raw_count(777) == ESP_FAIL);
    std::uint64_t count = 321; std::uint32_t resolution = 456;
    fake::fail_next(Op::GetCount);
    CHECK(timer.get_raw_count(count) == ESP_FAIL && count == 321);
    fake::fail_next(Op::GetCaptured);
    CHECK(timer.get_captured_count(count) == ESP_FAIL && count == 321);
    fake::fail_next(Op::Resolution);
    CHECK(timer.get_resolution(resolution) == ESP_FAIL && resolution == 456);
    CHECK(timer.close() == ESP_OK);
}

void close_and_destructor_errors() {
    for (Op operation : {Op::Stop, Op::Disable, Op::Delete}) {
        fake::reset();
        Timer timer;
        CHECK(timer.open() == ESP_OK && timer.enable() == ESP_OK && timer.start() == ESP_OK);
        const auto before = fake::calls(Op::Delete);
        fake::fail_next(operation);
        CHECK(timer.close() == ESP_FAIL);
        CHECK(timer.is_open() && timer.needs_recovery() && fake::allocated());
        if (operation != Op::Delete) CHECK(fake::calls(Op::Delete) == before);
        CHECK(timer.close() == ESP_OK && !fake::allocated());
    }
    fake::reset();
    {
        Timer timer;
        CHECK(timer.open() == ESP_OK);
        fake::fail_next(Op::Delete, ESP_ERR_INVALID_STATE);
        CHECK(timer.close() == ESP_ERR_INVALID_STATE);
        CHECK(timer.is_open() && timer.needs_recovery() && fake::allocated());
        CHECK(timer.close() == ESP_OK && !fake::allocated());
    }
    fake::reset();
    { Timer timer; CHECK(timer.open() == ESP_OK && timer.enable() == ESP_OK && timer.start() == ESP_OK); }
    CHECK(!fake::allocated());
}
#endif
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#if SOC_GPTIMER_SUPPORTED
    if (argc == 2) {
        Op failure;
        if (std::strcmp(argv[1], "destructor_stop_failure") == 0) failure = Op::Stop;
        else if (std::strcmp(argv[1], "destructor_disable_failure") == 0) failure = Op::Disable;
        else if (std::strcmp(argv[1], "destructor_delete_failure") == 0) failure = Op::Delete;
        else return 2;
        fake::reset();
        CallbackData context;
        {
            Timer timer;
            CHECK(timer.open() == ESP_OK);
            CHECK(timer.register_alarm_callback(callback, &context) == ESP_OK);
            CHECK(timer.set_alarm({1'000, 0, true}) == ESP_OK);
            CHECK(timer.enable() == ESP_OK && timer.start() == ESP_OK);
            CHECK(fake::fire() && context.count == 1);
            fake::fail_next(failure);
            std::puts("GPTIMER_DESTRUCTOR_FAILURE_ARMED");
            std::fflush(stdout);
        }
        return 8; // Destruction must not return while SDK ownership is unresolved.
    }
    if (argc != 1) return 2;
    closed_and_validation(); lifecycle_and_alarms(); transition_failures();
    operation_errors(); close_and_destructor_errors();
#else
    (void)argc; (void)argv;
    Timer timer;
    CHECK(!Timer::supported() && !timer.is_open());
    CHECK(timer.open() == ESP_ERR_NOT_SUPPORTED && !timer.native_handle());
    CHECK(timer.close() == ESP_ERR_NOT_SUPPORTED);
    CHECK(timer.enable() == ESP_ERR_NOT_SUPPORTED && timer.disable() == ESP_ERR_NOT_SUPPORTED);
    CHECK(timer.start() == ESP_ERR_NOT_SUPPORTED && timer.stop() == ESP_ERR_NOT_SUPPORTED);
    CHECK(timer.register_alarm_callback(nullptr) == ESP_ERR_NOT_SUPPORTED);
    CHECK(timer.set_alarm({1, 0, true}) == ESP_ERR_NOT_SUPPORTED && timer.clear_alarm() == ESP_ERR_NOT_SUPPORTED);
    CHECK(timer.set_raw_count(0) == ESP_ERR_NOT_SUPPORTED);
    std::uint64_t count = 13; std::uint32_t resolution = 17;
    CHECK(timer.get_raw_count(count) == ESP_ERR_NOT_SUPPORTED && count == 13);
    CHECK(timer.get_captured_count(count) == ESP_ERR_NOT_SUPPORTED && count == 13);
    CHECK(timer.get_resolution(resolution) == ESP_ERR_NOT_SUPPORTED && resolution == 17);
#endif
    std::printf("GPTIMER_CONTRACT_OK supported=%u checks=%u\n", Timer::supported() ? 1u : 0u, checks);
    return 0;
}

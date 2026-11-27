#include <Aspect.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
std::atomic<unsigned> checks{0};
void check(bool condition, const char* expression, unsigned line)
{
    ++checks;
    if (!condition) {
        ESP_LOGE("aspect_qa", "ASPECT_FIRMWARE_FAILED line=%u expression=%s", line, expression);
        std::abort();
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

constexpr TickType_t one_tick = 1;
std::uint32_t now_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

template<class Predicate>
bool wait_for(Predicate predicate, std::uint32_t timeout = 2000)
{
    const auto started = now_ms();
    do {
        if (predicate()) return true;
        vTaskDelay(one_tick);
    } while (now_ms() - started < timeout);
    return predicate();
}

bool wait_state(Aspect& owner, AspectState state) { return wait_for([&] { return owner.state() == state; }); }

AspectConfig config()
{
    AspectConfig value;
    value.memory.allocation = grasp::Placement::Internal;
    value.memory.taskStack = grasp::Placement::Internal;
    value.stackSizeBytes = 8192;
    value.priority = 2;
    value.coreId = 0;
    value.maxNodes = 8;
    value.maxDependenciesPerNode = 4;
    value.conditionPollIntervalMs = 1; // Less than one tick: must still block.
    value.defaultInitTimeoutMs = 1000;
    value.defaultStartTimeoutMs = 1000;
    value.defaultStopTimeoutMs = 1000;
    value.defaultDeinitTimeoutMs = 1000;
    value.defaultGroupTimeoutMs = 1000;
    return value;
}

struct Trace {
    std::array<int, 96> entries{};
    std::atomic<unsigned> count{0};
    void add(int value) {
        const auto index = count.load();
        CHECK(index < entries.size());
        entries[index] = value;
        count.store(index + 1);
    }
    void equals(std::initializer_list<int> expected) const {
        CHECK(count.load() == expected.size());
        unsigned index = 0;
        for (auto value : expected) CHECK(entries[index++] == value);
    }
};

void ordered_lifecycle()
{
    Trace trace;
    Aspect owner;
    std::atomic<unsigned> ready{0}, changes{0};
    CHECK(owner.init(config()));
    const auto initial = owner.getDiagnostics();
    CHECK(initial.state == AspectState::Idle);
    CHECK(initial.stackRegion == grasp::Region::Internal);
    // Register in reverse order to exercise graph order rather than insertion.
    CHECK(owner.add("network", [&] { trace.add(20); }, [&] { trace.add(23); })
        .depends("storage").start([&] { trace.add(21); }, [&] { trace.add(22); }));
    CHECK(owner.add("storage", [&] { trace.add(10); }, [&] { trace.add(13); })
        .start([&] { trace.add(11); }, [&] { trace.add(12); }));
    owner.onReady([&] { ++ready; });
    owner.onChange([&](AspectChange change) {
        ++changes;
        CHECK(change.message != nullptr && change.result.message != nullptr);
        (void)owner.getDiagnostics(); // Observer invocation is outside the lock.
    });
    grasp::resetAllocationDiagnostics();
    CHECK(owner.start());
    CHECK(wait_for([&] { return ready.load() == 1; }));
    CHECK(owner.state() == AspectState::Ready);
    CHECK(grasp::allocationDiagnostics().attempts == 0);
    trace.equals({10, 20, 11, 21});
    CHECK(owner.add("late", [] {}).result().status == AspectStatus::RegistrationClosed);
    CHECK(owner.stop());
    CHECK(wait_state(owner, AspectState::Stopped));
    trace.equals({10, 20, 11, 21, 22, 12, 23, 13});
    CHECK(grasp::allocationDiagnostics().attempts == 0);
    CHECK(owner.start());
    CHECK(wait_for([&] { return ready.load() == 2; }));
    CHECK(owner.stop());
    CHECK(wait_state(owner, AspectState::Stopped));
    CHECK(owner.getDiagnostics().bootCount == 2);
    CHECK(owner.end());
    CHECK(owner.end());
    CHECK(owner.state() == AspectState::Ended);
    CHECK(owner.getDiagnostics().stackHighWaterMarkBytes > 0);
    CHECK(changes.load() > 8);
    CHECK(!owner.start());
    ESP_LOGI("aspect_qa", "ASPECT_ORDER_RESTART_OK");
}

void pause_resume_and_stop()
{
    for (bool stop_paused : {false, true}) {
        Aspect owner;
        std::atomic<unsigned> initialized{0}, failed{0}, ready{0};
        std::atomic<bool> reason_ok{false};
        CHECK(owner.init(config()));
        CHECK(owner.add("held", [&] { ++initialized; }));
        owner.onReady([&] { ++ready; });
        owner.onFailed([&](AspectResult) { ++failed; });
        owner.onChange([&](AspectChange change) {
            if (change.state == AspectState::Paused)
                reason_ok = change.pauseReason && std::strlen(change.pauseReason) == 191 && change.pauseReason[0] == 'X';
        });
        std::array<char, 256> reason{};
        reason.fill('X'); reason.back() = '\0';
        CHECK(owner.pause(reason.data()));
        reason.fill('Y'); reason.back() = '\0'; // Stored reason must be copied.
        CHECK(owner.start());
        CHECK(wait_state(owner, AspectState::Paused));
        CHECK(owner.isPaused());
        CHECK(wait_for([&] { return reason_ok.load(); }));
        vTaskDelay(3);
        CHECK(initialized == 0 && ready == 0);
        if (stop_paused) {
            CHECK(owner.stop());
            CHECK(wait_state(owner, AspectState::Stopped));
            CHECK(initialized == 0 && failed == 0);
        } else {
            CHECK(owner.resume());
            CHECK(wait_for([&] { return ready.load() == 1; }));
            CHECK(initialized == 1 && !owner.isPaused());
        }
        CHECK(owner.end());
        CHECK(failed == 0);
    }
    ESP_LOGI("aspect_qa", "ASPECT_PAUSE_STOP_OK");
}

void groups_and_cancellation()
{
    for (bool cancel : {false, true}) {
        Aspect owner;
        std::atomic<bool> gate{false};
        std::atomic<unsigned> polls{0}, started{0}, failed{0};
        CHECK(owner.init(config()));
        CHECK(owner.add("network", [] {}));
        CHECK(owner.addGroup("online").depends("network").condition([&] { ++polls; return gate.load(); }).conditionPollInterval(1));
        CHECK(owner.add("client", [] {}).depends("online").start([&] { ++started; }));
        owner.onFailed([&](AspectResult) { ++failed; });
        CHECK(owner.start());
        CHECK(wait_for([&] { return polls.load() >= 2; }));
        CHECK(started == 0);
        if (cancel) {
            CHECK(owner.stop());
            CHECK(wait_state(owner, AspectState::Stopped));
            CHECK(failed == 0 && started == 0);
        } else {
            gate = true;
            CHECK(wait_state(owner, AspectState::Ready));
            CHECK(started == 1);
        }
        CHECK(owner.end());
    }
    // A slow false condition consumes actual elapsed time, not just nominal
    // poll delays. It must reach its timeout without waiting dozens of polls.
    Aspect owner;
    std::atomic<unsigned> polls{0};
    std::atomic<AspectStatus> failure{AspectStatus::Ok};
    CHECK(owner.init(config()));
    CHECK(owner.addGroup("slow").condition([&] { ++polls; vTaskDelay(2); return false; }, 35).conditionPollInterval(1));
    owner.onFailed([&](AspectResult result) { failure = result.status; });
    const auto started = now_ms();
    CHECK(owner.start());
    CHECK(wait_for([&] { return failure.load() != AspectStatus::Ok; }));
    CHECK(failure == AspectStatus::Timeout);
    CHECK(now_ms() - started < 400 && polls.load() <= 5);
    CHECK(owner.end());
    ESP_LOGI("aspect_qa", "ASPECT_GROUP_GATE_TIMEOUT_OK");
}

void optional_and_required_failure()
{
    for (bool required_child : {false, true}) {
        Trace trace;
        Aspect owner;
        std::atomic<unsigned> ready{0};
        std::atomic<AspectStatus> failed{AspectStatus::Ok};
        CHECK(owner.init(config()));
        CHECK(owner.add("healthy", [&] { trace.add(10); }, [&] { trace.add(13); }));
        CHECK(owner.add("optional", [&] { trace.add(20); return false; }).optional());
        auto child = owner.add("child", [&] { trace.add(30); }).depends("optional");
        if (!required_child) child.optional();
        CHECK(child);
        owner.onReady([&] { ++ready; });
        owner.onFailed([&](AspectResult result) { failed = result.status; });
        CHECK(owner.start());
        if (required_child) {
            CHECK(wait_for([&] { return failed.load() != AspectStatus::Ok; }));
            CHECK(failed == AspectStatus::DependencyFailed && ready == 0);
            trace.equals({10, 20, 13});
            CHECK(owner.getDiagnostics().rollbackCount == 1);
        } else {
            CHECK(wait_for([&] { return ready.load() == 1; }));
            const auto diagnostics = owner.getDiagnostics();
            CHECK(diagnostics.failedCount == 1 && diagnostics.skippedCount == 1);
            CHECK(diagnostics.readyCount == 1);
            trace.equals({10, 20});
            CHECK(failed == AspectStatus::Ok);
        }
        CHECK(owner.end());
    }
    Trace trace;
    Aspect owner;
    std::atomic<AspectStatus> failed{AspectStatus::Ok};
    CHECK(owner.init(config()));
    CHECK(owner.add("one", [&] { trace.add(10); }, [&] { trace.add(13); })
        .start([&] { trace.add(11); }, [&] { trace.add(12); }));
    CHECK(owner.add("two", [&] { trace.add(20); }, [&] { trace.add(23); }).depends("one")
        .start([&] { trace.add(21); return false; }));
    CHECK(owner.add("three", [&] { trace.add(30); }, [&] { trace.add(33); }).depends("two")
        .start([&] { trace.add(31); }));
    owner.onFailed([&](AspectResult result) { failed = result.status; });
    CHECK(owner.start());
    CHECK(wait_for([&] { return failed.load() != AspectStatus::Ok; }));
    CHECK(failed == AspectStatus::CallbackFailed);
    trace.equals({10, 20, 30, 11, 21, 12, 33, 23, 13});
    CHECK(owner.end());
    ESP_LOGI("aspect_qa", "ASPECT_FAILURE_ROLLBACK_OK");
}

void callback_controls_and_join_timeout()
{
    {
        Trace trace;
        Aspect owner;
        std::atomic<AspectStatus> end_status{AspectStatus::Ok};
        std::atomic<unsigned> failed{0};
        CHECK(owner.init(config()));
        CHECK(owner.add("stopper", [&] {
            trace.add(10);
            end_status = owner.end(10).status;
            CHECK(owner.stop());
        }, [&] { trace.add(13); }));
        CHECK(owner.add("unreached", [&] { trace.add(20); }).depends("stopper"));
        owner.onFailed([&](AspectResult) { ++failed; });
        CHECK(owner.start());
        CHECK(wait_state(owner, AspectState::Stopped));
        CHECK(end_status == AspectStatus::Busy && failed == 0);
        trace.equals({10, 13});
        CHECK(owner.end());
    }
    {
        Aspect owner;
        std::atomic<bool> entered{false}, release{false};
        std::atomic<unsigned> deinitialized{0}, failures{0};
        CHECK(owner.init(config()));
        CHECK(owner.add("cooperative", [&] {
            entered = true;
            while (!release.load()) vTaskDelay(one_tick);
        }, [&] { ++deinitialized; }));
        owner.onFailed([&](AspectResult) { ++failures; });
        CHECK(owner.start());
        CHECK(wait_for([&] { return entered.load(); }));
        CHECK(owner.end(20).status == AspectStatus::Timeout);
        release = true;
        CHECK(owner.end(2000));
        CHECK(deinitialized == 1 && failures == 0);
    }
    // A callback that returns success late still acquired resources; rollback
    // must perform its matching cleanup before the Timeout failure is reported.
    for (bool late_start : {false, true}) {
        Aspect owner;
        std::atomic<unsigned> stopped{0}, deinitialized{0};
        std::atomic<AspectStatus> failed{AspectStatus::Ok};
        CHECK(owner.init(config()));
        auto builder = owner.add("slow", [late_start] { if (!late_start) vTaskDelay(3); }, [&] { ++deinitialized; });
        if (late_start) builder.start([] { vTaskDelay(3); }, [&] { ++stopped; }).startTimeout(1);
        else builder.initTimeout(1);
        CHECK(builder);
        owner.onFailed([&](AspectResult result) { failed = result.status; });
        CHECK(owner.start());
        CHECK(wait_for([&] { return failed.load() != AspectStatus::Ok; }));
        CHECK(failed == AspectStatus::Timeout);
        CHECK(deinitialized == 1 && stopped == static_cast<unsigned>(late_start));
        CHECK(owner.end());
    }
    ESP_LOGI("aspect_qa", "ASPECT_CALLBACK_CONTROL_JOIN_OK");
}

void cleanup_failure_best_effort()
{
    Trace trace;
    Aspect owner;
    std::atomic<unsigned> ready{0}, cleanup_errors{0}, failures{0};
    CHECK(owner.init(config()));
    CHECK(owner.add("A", [&] { trace.add(10); }, [&] { trace.add(13); return false; })
        .start([&] { trace.add(11); }, [&] { trace.add(12); return false; }));
    CHECK(owner.add("B", [&] { trace.add(20); }, [&] { trace.add(23); return false; }).depends("A")
        .start([&] { trace.add(21); }, [&] { trace.add(22); return false; }));
    owner.onReady([&] { ++ready; });
    owner.onFailed([&](AspectResult) { ++failures; });
    owner.onChange([&](AspectChange change) {
        if (change.hasError && (change.state == AspectState::Stopping || change.state == AspectState::Deinitializing))
            ++cleanup_errors;
    });
    CHECK(owner.start());
    CHECK(wait_for([&] { return ready.load() == 1; }));
    CHECK(owner.pause("cleanup must not be suspended"));
    CHECK(owner.stop());
    CHECK(wait_state(owner, AspectState::Stopped));
    CHECK(cleanup_errors == 4 && failures == 0);
    trace.equals({10, 20, 11, 21, 22, 12, 23, 13});
    CHECK(owner.end());
    ESP_LOGI("aspect_qa", "ASPECT_CLEANUP_BEST_EFFORT_OK");
}

void validation_and_cycles()
{
    {
        Aspect owner;
        auto invalid = config(); invalid.stackSizeBytes = 1;
        CHECK(!owner.init(invalid));
        invalid = config(); invalid.priority = configMAX_PRIORITIES;
        CHECK(!owner.init(invalid));
        invalid = config(); invalid.coreId = configNUMBER_OF_CORES;
        CHECK(!owner.init(invalid));
        if (!grasp::supports(grasp::Placement::RequireExternal)) {
            invalid = config(); invalid.memory.allocation = grasp::Placement::RequireExternal;
            CHECK(owner.init(invalid).status == AspectStatus::OutOfMemory);
            invalid = config(); invalid.memory.taskStack = grasp::Placement::RequireExternal;
            CHECK(!owner.init(invalid));
        }
        CHECK(owner.init(config()));
        CHECK(owner.add("dependent", [] {}).depends("missing"));
        CHECK(owner.start().status == AspectStatus::MissingDependency);
        CHECK(owner.add("missing", [] {}));
        CHECK(owner.start());
        CHECK(wait_state(owner, AspectState::Ready));
        CHECK(owner.end());
    }
    {
        Aspect owner;
        CHECK(owner.init(config()));
        CHECK(owner.add("A", [] {}).depends("B"));
        CHECK(owner.add("B", [] {}).depends("A"));
        CHECK(owner.start().status == AspectStatus::CircularDependency);
        CHECK(owner.end());
    }
    const auto free_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (unsigned i = 0; i < 20; ++i) {
        Aspect owner;
        auto options = config(); options.coreId = tskNO_AFFINITY;
        CHECK(owner.init(options));
        CHECK(owner.add("cycle", [] {}));
        CHECK(owner.start());
        CHECK(wait_state(owner, AspectState::Ready));
        CHECK(owner.end());
        CHECK(owner.state() == AspectState::Ended);
    }
    vTaskDelay(3); // Allow the SDK idle task to retire any deferred bookkeeping.
    const auto free_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    CHECK(free_after + 256 >= free_before);
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("aspect_qa", "ASPECT_VALIDATION_LIFECYCLES_OK cycles=20");
}
} // namespace

extern "C" void app_main()
{
    const auto started = esp_timer_get_time();
    ordered_lifecycle();
    pause_resume_and_stop();
    groups_and_cancellation();
    optional_and_required_failure();
    callback_controls_and_join_timeout();
    cleanup_failure_best_effort();
    validation_and_cycles();
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("aspect_qa", "ASPECT_FIRMWARE_DONE checks=%u duration_us=%lld", checks.load(), esp_timer_get_time() - started);
}

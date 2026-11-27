#include <Aspect.h>
#include "FakeRtos.h"
using fake::millis;

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <exception>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {
void require(bool condition, const char *message) {
	if (!condition) {
		std::cerr << "FAIL: " << message << '\n';
		std::exit(1);
	}
}

bool waitForState(Aspect &aspect, AspectState expected, uint32_t timeoutMs = 1000) {
	const uint32_t started = millis();
	while (millis() - started < timeoutMs) {
		if (aspect.state() == expected) return true;
		std::this_thread::sleep_for(1ms);
	}
	return aspect.state() == expected;
}

void testDependencyAndShutdownOrder() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	std::mutex mutex;
	std::vector<std::string> calls;
	auto addCall = [&](const char *value) {
		std::lock_guard<std::mutex> lock(mutex);
		calls.emplace_back(value);
	};

	require(static_cast<bool>(aspect.add("storage", [&] { addCall("init-storage"); }, [&] { addCall("deinit-storage"); })
	                              .start([&] { addCall("start-storage"); }, [&] { addCall("stop-storage"); })),
	        "storage registration should succeed");
	require(static_cast<bool>(aspect.add("network", [&] { addCall("init-network"); }, [&] { addCall("deinit-network"); })
	                              .depends("storage")
	                              .start([&] { addCall("start-network"); }, [&] { addCall("stop-network"); })),
	        "network registration should succeed");
	require(static_cast<bool>(aspect.start()), "start should succeed");
	require(waitForState(aspect, AspectState::Ready), "aspect should become ready");
	require(static_cast<bool>(aspect.stop()), "stop should succeed");
	require(waitForState(aspect, AspectState::Stopped), "aspect should stop");

	const std::vector<std::string> expected = {
	    "init-storage", "init-network", "start-storage", "start-network",
	    "stop-network", "stop-storage", "deinit-network", "deinit-storage"
	};
	{
		std::lock_guard<std::mutex> lock(mutex);
		require(calls == expected, "lifecycle ordering should be dependency/reverse dependency ordered");
	}
	require(static_cast<bool>(aspect.end()), "end should succeed");
	require(aspect.getDiagnostics().stackHighWaterMarkBytes == 123 * sizeof(StackType_t), "stack high-water mark should remain byte-valued");
}

void testFailureRollback() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	std::mutex mutex;
	std::vector<std::string> calls;
	auto addCall = [&](const char *value) {
		std::lock_guard<std::mutex> lock(mutex);
		calls.emplace_back(value);
	};
	aspect.add("one", [&] { addCall("init-one"); }, [&] { addCall("deinit-one"); });
	aspect.add("two", [&]() -> AspectResult {
		addCall("init-two");
		return AspectResult::failure(AspectStatus::CallbackFailed, "boom");
	}, [&] { addCall("deinit-two"); }).depends("one");
	require(static_cast<bool>(aspect.start()), "start request should succeed");
	require(waitForState(aspect, AspectState::Failed), "aspect should fail");
	{
		std::lock_guard<std::mutex> lock(mutex);
		const std::vector<std::string> expected = {"init-one", "init-two", "deinit-one"};
		require(calls == expected, "rollback should deinitialize only initialized steps");
	}
	require(aspect.getDiagnostics().rollbackCount == 1, "rollback should be counted");
	require(static_cast<bool>(aspect.end()), "end should succeed after failure");
}

void testOptionalAndGroupPause() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	aspect.add("optional", [] { return false; }).optional();
	aspect.add("dependent", [] {}).depends("optional").optional();
	std::atomic<bool> gate{false};
	aspect.addGroup("gate").condition([&] { return gate.load(); }, 500).conditionPollInterval(2);
	require(static_cast<bool>(aspect.pause("maintenance")), "pause should succeed");
	require(static_cast<bool>(aspect.start()), "start should succeed");
	require(waitForState(aspect, AspectState::Paused), "aspect should pause before lifecycle work");
	gate = true;
	require(static_cast<bool>(aspect.resume()), "resume should succeed");
	require(waitForState(aspect, AspectState::Ready), "optional failures should not block ready");
	AspectDiag diag = aspect.getDiagnostics();
	require(diag.failedCount == 1, "optional failure should be recorded");
	require(diag.skippedCount == 1, "optional dependent should be skipped");
	require(static_cast<bool>(aspect.end()), "end should succeed");
}

void testCallbackSafety() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	aspect.add("app", [] {});
	std::atomic<bool> pausedCallbackEntered{false};
	std::atomic<bool> pauseReasonStable{false};
	std::atomic<bool> endRejected{false};
	aspect.onChange([&](AspectChange change) {
		if (change.state == AspectState::Paused && change.pauseReason != nullptr) {
			const std::string before = change.pauseReason;
			pausedCallbackEntered = true;
			std::this_thread::sleep_for(20ms);
			pauseReasonStable = before == change.pauseReason;
		}
	});
	aspect.onReady([&] {
		AspectResult result = aspect.end(20);
		endRejected = !result && result.status == AspectStatus::Busy;
	});
	require(static_cast<bool>(aspect.pause("snapshot-reason")), "pause should succeed");
	require(static_cast<bool>(aspect.start()), "start should succeed");
	const uint32_t started = millis();
	while (!pausedCallbackEntered && millis() - started < 500) std::this_thread::sleep_for(1ms);
	require(pausedCallbackEntered, "paused callback should run");
	require(static_cast<bool>(aspect.resume()), "resume should succeed concurrently with callback");
	require(waitForState(aspect, AspectState::Ready), "aspect should become ready");
	require(pauseReasonStable, "pause reason pointer should stay valid during callback");
	require(endRejected, "end should be rejected from the Aspect task");
	require(static_cast<bool>(aspect.end()), "external end should succeed");
}

void testLifecycleDoesNotAllocate() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	aspect.add("root", [] {}).start([] {}, [] {});
	aspect.add("dependent", [] {}).depends("root").start([] {}, [] {});
	const auto allocationsBefore = grasp::allocationDiagnostics().attempts;
	require(static_cast<bool>(aspect.start()), "start should succeed");
	require(waitForState(aspect, AspectState::Ready), "aspect should become ready");
	require(static_cast<bool>(aspect.stop()), "stop should succeed");
	require(waitForState(aspect, AspectState::Stopped), "aspect should stop");
	require(grasp::allocationDiagnostics().attempts == allocationsBefore, "lifecycle execution should not allocate Grasp-owned storage");
	require(static_cast<bool>(aspect.end()), "end should succeed");
}

void testPendingStartCancellationAndRestart() {
	Aspect aspect;
	require(static_cast<bool>(aspect.init()), "init should succeed");
	std::atomic<int> initCount{0};
	aspect.add("app", [&] { initCount++; });
	require(static_cast<bool>(aspect.start()), "start should succeed");
	AspectResult stopped = aspect.stop();
	require(static_cast<bool>(stopped), "immediate stop should succeed");
	std::this_thread::sleep_for(20ms);
	if (aspect.state() == AspectState::Stopped) {
		require(static_cast<bool>(aspect.start()), "restart should succeed");
		require(waitForState(aspect, AspectState::Ready), "restart should become ready");
	} else {
		require(aspect.state() == AspectState::Idle, "cancelled start should remain idle");
		require(initCount == 0, "cancelled pending start should not initialize");
		require(static_cast<bool>(aspect.start()), "start after cancellation should succeed");
		require(waitForState(aspect, AspectState::Ready), "start after cancellation should become ready");
	}
	require(static_cast<bool>(aspect.stop()), "stop should succeed");
	require(waitForState(aspect, AspectState::Stopped), "aspect should stop");
	require(static_cast<bool>(aspect.start()), "restart from stopped should succeed");
	require(waitForState(aspect, AspectState::Ready), "restart from stopped should become ready");
	require(static_cast<bool>(aspect.end()), "end should succeed");
}

void testMemoryPolicy() {
	AspectConfig defaults;
	require(defaults.memory.allocation == grasp::Placement::Default, "default allocation placement should stay backend-default");
	require(defaults.memory.taskStack == grasp::Placement::Internal, "default task stack should be internal");

	Aspect aspect;
	AspectConfig config;
	config.memory.allocation = grasp::Placement::PreferExternal;
	config.memory.taskStack = grasp::Placement::Internal;
	require(static_cast<bool>(aspect.init(config)), "internal Grasp policy should initialize");
	AspectDiag diag = aspect.getDiagnostics();
	require(diag.requestedStackPlacement == grasp::Placement::Internal, "diagnostics should expose requested stack placement");
	require(diag.stackRegion == grasp::Region::Unknown, "host diagnostics should report unknown physical region");
	require(diag.allocationPlacement == grasp::Placement::PreferExternal, "diagnostics should expose graph allocation placement");
	require(static_cast<bool>(aspect.end()), "policy test should end cleanly");

	Aspect invalidAspect;
	AspectConfig invalid;
	invalid.memory.taskStack = static_cast<grasp::Placement>(0xFF);
	AspectResult invalidResult = invalidAspect.init(invalid);
	require(!invalidResult && invalidResult.status == AspectStatus::InvalidArgument, "invalid Grasp policy should be rejected");
}
}

int main() {
	testDependencyAndShutdownOrder();
	testFailureRollback();
	testOptionalAndGroupPause();
	testCallbackSafety();
	testLifecycleDoesNotAllocate();
	testPendingStartCancellationAndRestart();
	testMemoryPolicy();
	std::cout << "Aspect host tests passed\n";
	return 0;
}

#pragma once

#include <Grasp.h>

#include <functional>
#include <initializer_list>
#include <type_traits>
#include <utility>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace aspect {

inline constexpr size_t MaxNodes = 256;
inline constexpr size_t MaxDependenciesPerNode = 256;
inline constexpr uint32_t MaxStackSizeBytes = 1024 * 1024;

struct AspectImpl;
class Aspect;
class AspectStepBuilder;
class AspectGroupBuilder;

enum class AspectStatus : uint8_t {
	Ok,
	NotInitialized,
	AlreadyInitialized,
	InvalidArgument,
	OutOfMemory,
	TaskCreateFailed,
	TooManyNodes,
	TooManyDependencies,
	DuplicateName,
	MissingDependency,
	CircularDependency,
	InvalidCallback,
	RegistrationClosed,
	Busy,
	Timeout,
	CallbackFailed,
	DependencyFailed,
	InternalError,
};

enum class AspectState : uint8_t {
	Idle,
	Booting,
	Starting,
	Ready,
	Paused,
	Stopping,
	Deinitializing,
	Stopped,
	Failed,
	Ended,
};

enum class AspectNodeType : uint8_t {
	Step,
	Group,
	None,
};

struct AspectResult {
	bool result = false;
	AspectStatus status = AspectStatus::InternalError;
	const char *message = "internal error";

	explicit operator bool() const {
		return result;
	}

	static AspectResult success(const char *message = "ok");
	static AspectResult failure(AspectStatus status, const char *message);
};

struct AspectConfig {
	grasp::MemoryPolicy memory{
	    .allocation = grasp::Placement::Default,
	    .taskStack = grasp::Placement::Internal,
	};

	uint32_t stackSizeBytes = 4096;
	UBaseType_t priority = 1;
	BaseType_t coreId = tskNO_AFFINITY;
	const char *taskName = "aspect-task";
	size_t maxNodes = 32;
	size_t maxDependenciesPerNode = 8;
	uint32_t defaultInitTimeoutMs = 30000;
	uint32_t defaultStartTimeoutMs = 30000;
	uint32_t defaultStopTimeoutMs = 30000;
	uint32_t defaultDeinitTimeoutMs = 30000;
	uint32_t defaultGroupTimeoutMs = 30000;
	uint32_t conditionPollIntervalMs = 100;
};

struct AspectChange {
	AspectState state = AspectState::Idle;
	AspectNodeType nodeType = AspectNodeType::None;
	const char *nodeName = nullptr;
	const char *pauseReason = nullptr;
	const char *message = "ok";
	bool isBooting = false;
	bool isStarting = false;
	bool isPaused = false;
	bool isStopping = false;
	bool isDeinitializing = false;
	bool isDone = false;
	bool hasError = false;
	AspectResult result = AspectResult::success();
	uint32_t durationMs = 0;
};

struct AspectDiag {
	size_t nodeCount = 0;
	size_t initializedCount = 0;
	size_t startedCount = 0;
	size_t readyCount = 0;
	size_t failedCount = 0;
	size_t skippedCount = 0;
	uint32_t bootCount = 0;
	uint32_t rollbackCount = 0;
	uint32_t changeCount = 0;
	size_t stackHighWaterMarkBytes = 0;
	AspectState state = AspectState::Idle;
	grasp::Placement requestedStackPlacement = grasp::Placement::Default;
	grasp::Region stackRegion = grasp::Region::Unknown;
	grasp::Placement allocationPlacement = grasp::Placement::Default;
};

using AspectCallback = std::function<AspectResult()>;
using AspectConditionCallback = std::function<bool()>;
using AspectChangeCallback = std::function<void(AspectChange)>;
using AspectReadyCallback = std::function<void()>;
using AspectFailedCallback = std::function<void(AspectResult)>;

namespace detail {
template <typename Callable>
AspectCallback makeLifecycleCallback(Callable callback) {
	if constexpr (std::is_same_v<std::nullptr_t, std::remove_cv_t<Callable>>) {
		return {};
	} else {
		if constexpr (std::is_pointer_v<Callable>) {
			if (callback == nullptr) return {};
		} else if constexpr (requires { callback.operator bool(); }) {
			if (!callback.operator bool()) return {};
		}
	return [callback = std::move(callback)]() mutable -> AspectResult {
		if constexpr (std::is_void_v<std::invoke_result_t<Callable>>) {
			callback();
			return AspectResult::success();
		} else if constexpr (std::is_same_v<
		                         std::remove_cv_t<std::remove_reference_t<std::invoke_result_t<Callable>>>,
		                         AspectResult>) {
			return callback();
		} else if constexpr (std::is_same_v<
		                         std::remove_cv_t<std::remove_reference_t<std::invoke_result_t<Callable>>>,
		                         bool>) {
			return callback() ? AspectResult::success()
			                  : AspectResult::failure(
			                        AspectStatus::CallbackFailed,
			                        "callback returned false"
			                    );
		} else {
			static_assert(
			    std::is_void_v<std::invoke_result_t<Callable>>,
			    "Aspect callbacks must return void, bool, or AspectResult"
			);
		}
	};
	}
}
} // namespace detail

class AspectStepBuilder {
  public:
	AspectStepBuilder() = default;

	explicit operator bool() const {
		return _result.result;
	}

	AspectResult result() const {
		return _result;
	}

	AspectStepBuilder &depends(const char *name);
	AspectStepBuilder &depends(std::initializer_list<const char *> names);
	AspectStepBuilder &optional();
	AspectStepBuilder &initTimeout(uint32_t timeoutMs);
	AspectStepBuilder &startTimeout(uint32_t timeoutMs);
	AspectStepBuilder &stopTimeout(uint32_t timeoutMs);
	AspectStepBuilder &deinitTimeout(uint32_t timeoutMs);

	template <typename Start>
	AspectStepBuilder &start(Start startCallback) {
		return start(std::move(startCallback), nullptr);
	}

	template <typename Start, typename Stop>
	AspectStepBuilder &start(Start startCallback, Stop stopCallback) {
		if (!_result) {
			return *this;
		}
		AspectCallback startFn = detail::makeLifecycleCallback(std::move(startCallback));
		AspectCallback stopFn;
		if constexpr (!std::is_same_v<std::nullptr_t, std::remove_cv_t<Stop>>) {
			stopFn = detail::makeLifecycleCallback(std::move(stopCallback));
		}
		_result = setStartCallbacks(startFn, stopFn);
		return *this;
	}

  private:
	friend class Aspect;

	AspectStepBuilder(Aspect *aspect, size_t index, AspectResult result);

	AspectResult setStartCallbacks(AspectCallback startCallback, AspectCallback stopCallback);

	Aspect *_aspect = nullptr;
	size_t _index = 0;
	AspectResult _result = AspectResult::failure(AspectStatus::InternalError, "invalid builder");
};

class AspectGroupBuilder {
  public:
	AspectGroupBuilder() = default;

	explicit operator bool() const {
		return _result.result;
	}

	AspectResult result() const {
		return _result;
	}

	AspectGroupBuilder &depends(const char *name);
	AspectGroupBuilder &depends(std::initializer_list<const char *> names);
	AspectGroupBuilder &optional();
	AspectGroupBuilder &condition(AspectConditionCallback callback);
	AspectGroupBuilder &condition(AspectConditionCallback callback, uint32_t timeoutMs);
	AspectGroupBuilder &conditionPollInterval(uint32_t intervalMs);

  private:
	friend class Aspect;

	AspectGroupBuilder(Aspect *aspect, size_t index, AspectResult result);

	Aspect *_aspect = nullptr;
	size_t _index = 0;
	AspectResult _result = AspectResult::failure(AspectStatus::InternalError, "invalid builder");
};

class Aspect {
  public:
	Aspect();
	~Aspect();

	Aspect(const Aspect &) = delete;
	Aspect &operator=(const Aspect &) = delete;

	AspectResult init(const AspectConfig &config = AspectConfig());
	/// Accept a boot/restart request; readiness is asynchronous. The graph is
	/// frozen by the first accepted start. Failed or stopped runs may be retried.
	AspectResult start();
	AspectResult stop();
	/// Cooperative shutdown. Zero waits without a deadline. A timed-out end may
	/// be retried; concurrent joiners and calls from this worker return Busy.
	AspectResult end(uint32_t timeoutMs = 5000);
	AspectResult pause(const char *reason = nullptr);
	AspectResult resume();

	bool isPaused();
	AspectState state();
	AspectDiag getDiagnostics();

	void onChange(AspectChangeCallback callback);
	void onReady(AspectReadyCallback callback);
	void onFailed(AspectFailedCallback callback);

	template <typename Init>
	AspectStepBuilder add(const char *name, Init initCallback) {
		return add(name, std::move(initCallback), nullptr);
	}

	template <typename Init, typename Deinit>
	AspectStepBuilder add(const char *name, Init initCallback, Deinit deinitCallback) {
		AspectCallback initFn = detail::makeLifecycleCallback(std::move(initCallback));
		AspectCallback deinitFn;
		if constexpr (!std::is_same_v<std::nullptr_t, std::remove_cv_t<Deinit>>) {
			deinitFn = detail::makeLifecycleCallback(std::move(deinitCallback));
		}
		return addStep(name, initFn, deinitFn);
	}

	AspectGroupBuilder addGroup(const char *name);

	const char *statusToString(AspectStatus status) const;
	const char *stateToString(AspectState state) const;
	const char *nodeTypeToString(AspectNodeType type) const;

  private:
	friend class AspectStepBuilder;
	friend class AspectGroupBuilder;

	AspectStepBuilder addStep(const char *name, AspectCallback initCallback, AspectCallback deinitCallback);
	AspectResult addDependency(size_t index, const char *name);
	AspectResult setOptional(size_t index);
	AspectResult setStepStartCallbacks(
	    size_t index,
	    AspectCallback startCallback,
	    AspectCallback stopCallback
	);
	AspectResult setStepTimeout(size_t index, uint8_t timeoutKind, uint32_t timeoutMs);
	AspectResult setGroupCondition(
	    size_t index,
	    AspectConditionCallback callback,
	    uint32_t timeoutMs,
	    bool hasTimeoutOverride
	);
	AspectResult setGroupPollInterval(size_t index, uint32_t intervalMs);

	grasp::UniquePtr<AspectImpl> _impl;
};

} // namespace aspect

#ifndef ASPECT_DISABLE_GLOBAL_ALIASES
using Aspect = aspect::Aspect;
using AspectCallback = aspect::AspectCallback;
using AspectChange = aspect::AspectChange;
using AspectChangeCallback = aspect::AspectChangeCallback;
using AspectConditionCallback = aspect::AspectConditionCallback;
using AspectConfig = aspect::AspectConfig;
using AspectDiag = aspect::AspectDiag;
using AspectFailedCallback = aspect::AspectFailedCallback;
using AspectGroupBuilder = aspect::AspectGroupBuilder;
using AspectNodeType = aspect::AspectNodeType;
using AspectReadyCallback = aspect::AspectReadyCallback;
using AspectResult = aspect::AspectResult;
using AspectState = aspect::AspectState;
using AspectStatus = aspect::AspectStatus;
using AspectStepBuilder = aspect::AspectStepBuilder;
#endif

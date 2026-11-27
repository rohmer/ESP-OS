#include "Aspect.h"

#include <grasp/freertos/Mutex.h>
#include <grasp/freertos/Task.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <limits>
#include <cstdlib>

#if defined(ESP_PLATFORM) || defined(ESP32)
#include "esp_timer.h"
#else
#include <chrono>
#endif

namespace aspect {

namespace {
constexpr uint32_t kWaitPollMs = 10;
constexpr uint32_t kTaskStartTimeoutMs = 1000;
constexpr size_t kEventTextBytes = 192;
constexpr uint8_t kInitTimeout = 0;
constexpr uint8_t kStartTimeout = 1;
constexpr uint8_t kStopTimeout = 2;
constexpr uint8_t kDeinitTimeout = 3;
constexpr size_t kMinStackSizeBytes = 1024;

uint64_t aspectMillis() {
#if defined(ESP_PLATFORM) || defined(ESP32)
	return static_cast<uint64_t>(esp_timer_get_time()) / 1000;
#else
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
	    std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

TickType_t waitTicks(uint32_t milliseconds) {
	const uint64_t converted = (static_cast<uint64_t>(milliseconds) * configTICK_RATE_HZ + 999) / 1000;
	const uint64_t maximum = static_cast<uint64_t>(portMAX_DELAY) - 1;
	return static_cast<TickType_t>(std::max<uint64_t>(1, std::min(converted, maximum)));
}

uint32_t reportedDuration(uint64_t milliseconds) {
	return static_cast<uint32_t>(std::min<uint64_t>(milliseconds, std::numeric_limits<uint32_t>::max()));
}

void copyText(char *destination, size_t destinationSize, const char *source) {
	if (destination == nullptr || destinationSize == 0) return;
	if (source == nullptr) source = "";
	size_t length = 0;
	while (length + 1 < destinationSize && source[length] != '\0') ++length;
	std::memmove(destination, source, length);
	destination[length] = '\0';
}

bool isValidStackSize(size_t stackBytes) {
	if (stackBytes < kMinStackSizeBytes || stackBytes > MaxStackSizeBytes ||
	    (stackBytes % sizeof(StackType_t)) != 0) return false;
#if defined(ESP_PLATFORM) || defined(ESP32)
	return stackBytes >= static_cast<size_t>(configMINIMAL_STACK_SIZE);
#else
	return stackBytes / sizeof(StackType_t) >= static_cast<size_t>(configMINIMAL_STACK_SIZE);
#endif
}
} // namespace

template <typename T>
class AspectPlacedVector {
  public:
	AspectPlacedVector() noexcept
	    : _storage(std::in_place, grasp::Allocator<T>{grasp::Placement::Default}) {}

	void resetPlacement(grasp::Placement placement) {
		_storage.reset();
		_storage.emplace(grasp::Allocator<T>{placement});
	}

	bool empty() const { return _storage->empty(); }
	size_t size() const { return _storage->size(); }
	void clear() { _storage->clear(); }
	void reserve(size_t capacity) { _storage->reserve(capacity); }
	void resize(size_t size) { _storage->resize(size); }

	T &operator[](size_t index) { return (*_storage)[index]; }
	const T &operator[](size_t index) const { return (*_storage)[index]; }

	auto begin() { return _storage->begin(); }
	auto end() { return _storage->end(); }
	auto begin() const { return _storage->begin(); }
	auto end() const { return _storage->end(); }
	auto rbegin() { return _storage->rbegin(); }
	auto rend() { return _storage->rend(); }

	template <typename U>
	void push_back(U &&value) {
		_storage->push_back(std::forward<U>(value));
	}

  private:
	std::optional<grasp::Vector<T>> _storage;
};

namespace {
enum class DependencyState : uint8_t {
	Ready,
	Waiting,
	FailedRequired,
	SkipOptional,
};

struct AspectNodeState {
	AspectNodeType type = AspectNodeType::None;
	bool optional = false;
	bool initialized = false;
	bool started = false;
	bool ready = false;
	bool failed = false;
	bool skipped = false;
	bool hasStartCallback = false;
};

class AspectLock {
  public:
	explicit AspectLock(grasp::FreeRTOS::RecursiveMutex &mutex)
	    : _mutex(mutex), _locked(mutex.lock()) {}

	~AspectLock() {
		if (_locked) _mutex.unlock();
	}

	AspectLock(const AspectLock &) = delete;
	AspectLock &operator=(const AspectLock &) = delete;

	explicit operator bool() const { return _locked; }

  private:
	grasp::FreeRTOS::RecursiveMutex &_mutex;
	bool _locked = false;
};
} // namespace

struct AspectNode {
	explicit AspectNode(grasp::Placement placement = grasp::Placement::Default)
	    : allocationPlacement(placement),
	      name(grasp::Allocator<char>{placement}),
	      dependencyNames(grasp::Allocator<grasp::String>{placement}),
	      dependencies(grasp::Allocator<size_t>{placement}) {}

	grasp::Placement allocationPlacement = grasp::Placement::Default;
	AspectNodeType type = AspectNodeType::Step;
	grasp::String name;
	grasp::Vector<grasp::String> dependencyNames;
	grasp::Vector<size_t> dependencies;
	AspectCallback initCallback;
	AspectCallback deinitCallback;
	AspectCallback startCallback;
	AspectCallback stopCallback;
	AspectConditionCallback conditionCallback;
	bool optional = false;
	bool initialized = false;
	bool started = false;
	bool ready = false;
	bool failed = false;
	bool skipped = false;
	bool hasInitTimeout = false;
	bool hasStartTimeout = false;
	bool hasStopTimeout = false;
	bool hasDeinitTimeout = false;
	bool hasGroupTimeout = false;
	bool hasPollInterval = false;
	uint32_t initTimeoutMs = 0;
	uint32_t startTimeoutMs = 0;
	uint32_t stopTimeoutMs = 0;
	uint32_t deinitTimeoutMs = 0;
	uint32_t groupTimeoutMs = 0;
	uint32_t pollIntervalMs = 0;
};

struct AspectImpl {
	AspectImpl() noexcept : mutex(grasp::FreeRTOS::RecursiveMutex::create()) {}

	AspectConfig config{};
	grasp::FreeRTOS::RecursiveMutex mutex;
	AspectPlacedVector<AspectNode> nodes;
	AspectPlacedVector<size_t> initOrder;
	AspectPlacedVector<size_t> startOrder;
	AspectPlacedVector<uint8_t> validationMarks;
	std::shared_ptr<AspectChangeCallback> changeCallback;
	std::shared_ptr<AspectReadyCallback> readyCallback;
	std::shared_ptr<AspectFailedCallback> failedCallback;
	grasp::FreeRTOS::Task task;
	bool initialized = false;
	bool registrationClosed = false;
	bool graphPrepared = false;
	bool startRequested = false;
	bool stopRequested = false;
	bool ending = false;
	bool taskRunning = false;
	bool taskExitReady = false;
	bool joinInProgress = false;
	bool paused = false;
	std::array<char, kEventTextBytes> pauseReason{};
	AspectState currentState = AspectState::Idle;
	grasp::Region stackRegion = grasp::Region::Unknown;
	uint32_t bootCount = 0;
	uint32_t rollbackCount = 0;
	uint32_t changeCount = 0;
	size_t stackHighWaterMarkBytes = 0;

	void initializeStorage(grasp::Placement placement, const AspectConfig &incomingConfig) {
		nodes.resetPlacement(placement);
		initOrder.resetPlacement(placement);
		startOrder.resetPlacement(placement);
		validationMarks.resetPlacement(placement);
		nodes.reserve(incomingConfig.maxNodes);
		initOrder.reserve(incomingConfig.maxNodes);
		startOrder.reserve(incomingConfig.maxNodes);
		validationMarks.resize(incomingConfig.maxNodes);
	}

	static void taskEntry(void *arg) {
		static_cast<AspectImpl *>(arg)->taskLoop();
	}

	AspectResult notifyTask() {
		AspectLock lock(mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		const auto handle = task.handle();
		if (handle == nullptr) {
			return AspectResult::failure(AspectStatus::NotInitialized, "aspect task is not available");
		}
		xTaskNotifyGive(handle);
		return AspectResult::success();
	}

	bool isEnding() {
		AspectLock lock(mutex);
		return lock && ending;
	}

	bool shouldStop() {
		AspectLock lock(mutex);
		return lock && stopRequested;
	}

	bool isPausedFlag() {
		AspectLock lock(mutex);
		return lock && paused;
	}

	void emitChange(
	    AspectState state,
	    AspectNodeType nodeType,
	    const char *nodeName,
	    const char *message,
	    AspectResult result = AspectResult::success(),
	    uint32_t durationMs = 0
	) {
		std::shared_ptr<AspectChangeCallback> callback;
		AspectChange change;
		std::array<char, kEventTextBytes> pauseReasonSnapshot{};
		std::array<char, kEventTextBytes> messageSnapshot{};
		{
			AspectLock lock(mutex);
			if (!lock) return;
			currentState = state;
			changeCount++;
			callback = changeCallback;
			copyText(pauseReasonSnapshot.data(), pauseReasonSnapshot.size(), pauseReason.data());
			copyText(
			    messageSnapshot.data(),
			    messageSnapshot.size(),
			    message != nullptr ? message : result.message
			);
			change.state = state;
			change.nodeType = nodeType;
			change.nodeName = nodeName;
			change.pauseReason = pauseReasonSnapshot[0] == '\0' ? nullptr : pauseReasonSnapshot.data();
			change.message = messageSnapshot.data();
			change.isBooting = state == AspectState::Booting;
			change.isStarting = state == AspectState::Starting;
			change.isPaused = paused || state == AspectState::Paused;
			change.isStopping = state == AspectState::Stopping;
			change.isDeinitializing = state == AspectState::Deinitializing;
			change.isDone = state == AspectState::Ready || state == AspectState::Stopped ||
			                state == AspectState::Failed || state == AspectState::Ended;
			change.hasError = !result;
			change.result = result;
			change.result.message = messageSnapshot.data();
			change.durationMs = durationMs;
		}
		if (callback && *callback) (*callback)(change);
	}

	void emitReady() {
		std::shared_ptr<AspectReadyCallback> callback;
		{
			AspectLock lock(mutex);
			if (!lock) return;
			callback = readyCallback;
		}
		if (callback && *callback) (*callback)();
	}

	void emitFailed(AspectResult result) {
		std::shared_ptr<AspectFailedCallback> callback;
		std::array<char, kEventTextBytes> messageSnapshot{};
		{
			AspectLock lock(mutex);
			if (!lock) return;
			callback = failedCallback;
			copyText(messageSnapshot.data(), messageSnapshot.size(), result.message);
			result.message = messageSnapshot.data();
		}
		if (callback && *callback) (*callback)(result);
	}

	size_t findNodeIndex(const char *name) const {
		if (name == nullptr) return nodes.size();
		for (size_t i = 0; i < nodes.size(); ++i) {
			if (nodes[i].name == name) return i;
		}
		return nodes.size();
	}

	AspectResult validateRegistrationOpen() const {
		if (!initialized) {
			return AspectResult::failure(AspectStatus::NotInitialized, "aspect is not initialized");
		}
		if (registrationClosed) {
			return AspectResult::failure(AspectStatus::RegistrationClosed, "registration is closed after start");
		}
		return AspectResult::success();
	}

	AspectResult prepareGraphLocked() {
		if (nodes.empty()) {
			return AspectResult::failure(AspectStatus::InvalidArgument, "at least one node is required");
		}
		for (size_t i = 0; i < nodes.size(); ++i) {
			AspectNode &node = nodes[i];
			if (node.name.empty()) {
				return AspectResult::failure(AspectStatus::InvalidArgument, "node name is required");
			}
			if (node.type == AspectNodeType::Step && !node.initCallback) {
				return AspectResult::failure(AspectStatus::InvalidCallback, "init callback is required");
			}
			node.dependencies.clear();
			for (const grasp::String &dependencyName : node.dependencyNames) {
				const size_t dependencyIndex = findNodeIndex(dependencyName.c_str());
				if (dependencyIndex >= nodes.size()) {
					return AspectResult::failure(AspectStatus::MissingDependency, "dependency was not registered");
				}
				node.dependencies.push_back(dependencyIndex);
			}
		}
		std::fill(validationMarks.begin(), validationMarks.end(), 0);
		// Iterative elimination bounds stack use independently of graph depth.
		size_t resolved = 0;
		while (resolved < nodes.size()) {
			bool progressed = false;
			for (size_t i = 0; i < nodes.size(); ++i) {
				if (validationMarks[i] != 0) continue;
				bool ready = true;
				for (size_t dependency : nodes[i].dependencies) {
					if (validationMarks[dependency] == 0) { ready = false; break; }
				}
				if (ready) { validationMarks[i] = 1; ++resolved; progressed = true; }
			}
			if (!progressed) return AspectResult::failure(AspectStatus::CircularDependency, "dependency cycle detected");
		}
		graphPrepared = true;
		return AspectResult::success("dependency graph prepared");
	}

	bool getNodeState(size_t index, AspectNodeState &out) {
		AspectLock lock(mutex);
		if (!lock || index >= nodes.size()) return false;
		const AspectNode &node = nodes[index];
		out.type = node.type;
		out.optional = node.optional;
		out.initialized = node.initialized;
		out.started = node.started;
		out.ready = node.ready;
		out.failed = node.failed;
		out.skipped = node.skipped;
		out.hasStartCallback = static_cast<bool>(node.startCallback);
		return true;
	}

	DependencyState dependencyState(size_t index, bool initWave) {
		AspectLock lock(mutex);
		if (!lock || index >= nodes.size()) return DependencyState::FailedRequired;
		const AspectNode &node = nodes[index];
		for (size_t dependencyIndex : node.dependencies) {
			if (dependencyIndex >= nodes.size()) return DependencyState::FailedRequired;
			const AspectNode &dependency = nodes[dependencyIndex];
			if (initWave && dependency.type == AspectNodeType::Group) continue;
			if (dependency.failed || dependency.skipped) {
				return node.optional ? DependencyState::SkipOptional : DependencyState::FailedRequired;
			}
			if (initWave ? !dependency.initialized : !dependency.ready) {
				return DependencyState::Waiting;
			}
		}
		return DependencyState::Ready;
	}

	bool allStepsInitialized() {
		AspectLock lock(mutex);
		if (!lock) return false;
		for (const AspectNode &node : nodes) {
			if (node.type == AspectNodeType::Step && !node.initialized && !node.failed && !node.skipped) {
				return false;
			}
		}
		return true;
	}

	bool allNodesDone() {
		AspectLock lock(mutex);
		if (!lock) return false;
		for (const AspectNode &node : nodes) {
			if (!node.ready && !node.failed && !node.skipped) return false;
		}
		return true;
	}

	bool waitIfPaused(bool ignoreStop = false) {
		if (ignoreStop) return true;
		bool emitted = false;
		AspectState resumeState = AspectState::Booting;
		{
			AspectLock lock(mutex);
			if (lock) resumeState = currentState;
		}
		while (isPausedFlag() && !shouldStop() && !isEnding()) {
			if (!emitted) {
				emitChange(AspectState::Paused, AspectNodeType::None, nullptr, "aspect paused");
				emitted = true;
			}
			ulTaskNotifyTake(pdTRUE, waitTicks(kWaitPollMs));
		}
		if (emitted && !shouldStop() && !isEnding()) {
			emitChange(resumeState, AspectNodeType::None, nullptr, "aspect resumed");
		}
		return !shouldStop() && !isEnding();
	}

	uint32_t resolveTimeout(const AspectNode &node, uint8_t kind) const {
		switch (kind) {
		case kInitTimeout: return node.hasInitTimeout ? node.initTimeoutMs : config.defaultInitTimeoutMs;
		case kStartTimeout: return node.hasStartTimeout ? node.startTimeoutMs : config.defaultStartTimeoutMs;
		case kStopTimeout: return node.hasStopTimeout ? node.stopTimeoutMs : config.defaultStopTimeoutMs;
		case kDeinitTimeout: return node.hasDeinitTimeout ? node.deinitTimeoutMs : config.defaultDeinitTimeoutMs;
		default: return 0;
		}
	}

	AspectResult runLifecycleCallback(
	    size_t index,
	    const AspectCallback &callback,
	    uint32_t timeoutMs,
	    AspectState state,
	    const char *startMessage,
	    bool ignoreStop = false,
	    bool *completedSuccessfully = nullptr
	) {
		if (completedSuccessfully) *completedSuccessfully = false;
		if (!callback) return AspectResult::success();
		if (!waitIfPaused(ignoreStop)) return AspectResult::failure(AspectStatus::Busy, "aspect stopped");
		const char *name = nodes[index].name.c_str();
		const AspectNodeType type = nodes[index].type;
		emitChange(state, type, name, startMessage);
		if (!waitIfPaused(ignoreStop)) return AspectResult::failure(AspectStatus::Busy, "aspect stopped");
		const uint64_t startMs = aspectMillis();
		AspectResult result = callback();
		if (completedSuccessfully) *completedSuccessfully = static_cast<bool>(result);
		const uint64_t elapsedMs = aspectMillis() - startMs;
		if (result && timeoutMs > 0 && elapsedMs > timeoutMs) {
			result = AspectResult::failure(AspectStatus::Timeout, "callback timed out");
		}
		emitChange(state, type, name, result.message, result, reportedDuration(elapsedMs));
		return result;
	}

	AspectResult waitForGroup(size_t index) {
		const AspectNode &group = nodes[index];
		const uint32_t timeoutMs = group.hasGroupTimeout ? group.groupTimeoutMs : config.defaultGroupTimeoutMs;
		const uint32_t pollMs = group.hasPollInterval ? group.pollIntervalMs : config.conditionPollIntervalMs;
		if (!waitIfPaused()) return AspectResult::failure(AspectStatus::Busy, "aspect stopped");
		uint64_t elapsedMs = 0;
		emitChange(AspectState::Starting, group.type, group.name.c_str(), "waiting for group");
		while (!shouldStop() && !isEnding()) {
			if (!waitIfPaused()) return AspectResult::failure(AspectStatus::Busy, "aspect stopped");
			if (timeoutMs > 0 && elapsedMs >= timeoutMs) {
				const AspectResult result = AspectResult::failure(AspectStatus::Timeout, "group condition timed out");
				emitChange(AspectState::Starting, group.type, group.name.c_str(), result.message, result);
				return result;
			}
			const auto conditionStart = aspectMillis();
			const bool ready = !group.conditionCallback || group.conditionCallback();
			elapsedMs += aspectMillis() - conditionStart;
			if (timeoutMs > 0 && elapsedMs >= timeoutMs) {
				const auto result = AspectResult::failure(AspectStatus::Timeout, "group condition timed out");
				emitChange(AspectState::Starting, group.type, group.name.c_str(), result.message, result);
				return result;
			}
			if (ready) {
				emitChange(AspectState::Starting, group.type, group.name.c_str(), "group ready");
				return AspectResult::success("group ready");
			}
			uint32_t delayMs = pollMs == 0 ? 1 : pollMs;
			if (timeoutMs > 0) delayMs = static_cast<uint32_t>(std::min<uint64_t>(delayMs, timeoutMs - elapsedMs));
			const auto waitStart = aspectMillis();
			ulTaskNotifyTake(pdTRUE, waitTicks(delayMs));
			elapsedMs += aspectMillis() - waitStart;
		}
		return AspectResult::failure(AspectStatus::Busy, "aspect stopped");
	}

	void resetRunState() {
		AspectLock lock(mutex);
		if (!lock) return;
		initOrder.clear();
		startOrder.clear();
		for (AspectNode &node : nodes) {
			node.initialized = false;
			node.started = false;
			node.ready = false;
			node.failed = false;
			node.skipped = false;
		}
	}

	AspectResult markOptionalFailure(size_t index, AspectResult result, AspectState state) {
		{
			AspectLock lock(mutex);
			if (!lock || index >= nodes.size()) {
				return AspectResult::failure(AspectStatus::InvalidArgument, "invalid node");
			}
			nodes[index].failed = true;
			nodes[index].ready = false;
		}
		emitChange(state, nodes[index].type, nodes[index].name.c_str(), result.message, result);
		return AspectResult::success("optional node failed");
	}

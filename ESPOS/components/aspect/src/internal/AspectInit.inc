Aspect::Aspect() : _impl(grasp::makeUnique<AspectImpl>(grasp::Placement::Internal)) {}

Aspect::~Aspect() {
	if (!_impl) return;
	// A failed mutex constructor prevents init() from ever creating a task.
	// Keep this checked OutOfMemory path safe to destroy without locking.
	if (!_impl->mutex) return;
	bool calledFromAspectTask = false;
	{
		AspectLock lock(_impl->mutex);
		if (lock && _impl->initialized &&
		    _impl->task.handle() == xTaskGetCurrentTaskHandle()) {
			_impl->ending = true;
			_impl->stopRequested = true;
			_impl->startRequested = false;
			calledFromAspectTask = true;
		}
	}
	if (calledFromAspectTask) {
		// Deleting this owner on its own stack cannot safely reclaim task storage
		// or continue callbacks. Reject the ownership error instead of leaking it.
		std::abort();
	}
	if (!end(0)) std::abort();
}

AspectResult Aspect::init(const AspectConfig &config) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	if (!_impl->mutex) {
		return AspectResult::failure(AspectStatus::OutOfMemory, "aspect mutex allocation failed");
	}
	if (!grasp::validMemoryPolicy(config.memory)) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid memory placement");
	}
	if (config.maxNodes == 0 || config.maxNodes > MaxNodes ||
	    config.maxDependenciesPerNode == 0 || config.maxDependenciesPerNode > MaxDependenciesPerNode) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid aspect limits");
	}
	if (config.memory.allocation == grasp::Placement::RequireExternal &&
	    !grasp::supports(grasp::Placement::RequireExternal)) {
		return AspectResult::failure(AspectStatus::OutOfMemory, "required external graph storage is unavailable");
	}
	if (!isValidStackSize(config.stackSizeBytes)) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid stack size");
	}
	const bool unpinned = config.coreId == tskNO_AFFINITY ||
	                      config.coreId == grasp::FreeRTOS::NoAffinity;
	if (config.priority >= configMAX_PRIORITIES || !config.taskName || config.taskName[0] == '\0' ||
	    (!unpinned && (config.coreId < 0 || config.coreId >= configNUMBER_OF_CORES))) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid task configuration");
	}

	TaskHandle_t taskHandle = nullptr;
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (_impl->ending || _impl->currentState == AspectState::Ended) {
			return AspectResult::failure(AspectStatus::Busy, "aspect has ended");
		}
		if (_impl->initialized) {
			return AspectResult::failure(AspectStatus::AlreadyInitialized, "aspect is already initialized");
		}

		_impl->config = config;
		_impl->initializeStorage(config.memory.allocation, config);
		_impl->registrationClosed = false;
		_impl->graphPrepared = false;
		_impl->startRequested = false;
		_impl->stopRequested = false;
		_impl->ending = false;
		_impl->taskRunning = false;
		_impl->taskExitReady = false;
		_impl->joinInProgress = false;
		_impl->paused = false;
		_impl->pauseReason.fill('\0');
		_impl->stackHighWaterMarkBytes = 0;
		_impl->stackRegion = grasp::Region::Unknown;

		auto task = grasp::FreeRTOS::Task::create(
		    AspectImpl::taskEntry,
		    _impl.get(),
		    grasp::FreeRTOS::TaskConfig{
		        .name = config.taskName,
		        .stackBytes = config.stackSizeBytes,
		        .stackPlacement = config.memory.taskStack,
		        .priority = config.priority,
		        .affinity = unpinned ? grasp::FreeRTOS::NoAffinity : config.coreId,
		    }
		);
		if (!task) {
			return AspectResult::failure(AspectStatus::TaskCreateFailed, "aspect task create failed");
		}
		_impl->task = std::move(task);
		_impl->stackRegion = _impl->task.stackRegion();
		_impl->initialized = true;
		_impl->currentState = AspectState::Idle;
		taskHandle = _impl->task.handle();
	}

	if (taskHandle != nullptr) xTaskNotifyGive(taskHandle);
	const uint64_t startMs = aspectMillis();
	while (true) {
		{
			AspectLock lock(_impl->mutex);
			if (lock && _impl->taskRunning) break;
		}
		if (aspectMillis() - startMs >= kTaskStartTimeoutMs) {
			(void)end(kTaskStartTimeoutMs);
			return AspectResult::failure(AspectStatus::Timeout, "aspect task start timed out");
		}
		vTaskDelay(waitTicks(1));
	}
	return AspectResult::success("aspect initialized");
}

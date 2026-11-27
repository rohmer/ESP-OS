AspectResult Aspect::start() {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (_impl->ending) return AspectResult::failure(AspectStatus::Busy, "aspect is ending");
		if (!_impl->initialized) return AspectResult::failure(AspectStatus::NotInitialized, "aspect is not initialized");
		if (_impl->currentState == AspectState::Ended) return AspectResult::failure(AspectStatus::Busy, "aspect has ended");
		if (_impl->startRequested || (_impl->currentState != AspectState::Idle &&
		    _impl->currentState != AspectState::Stopped && _impl->currentState != AspectState::Failed)) {
			return AspectResult::failure(AspectStatus::Busy, _impl->currentState == AspectState::Ready ? "aspect is already ready" : "aspect is busy");
		}
		if (!_impl->graphPrepared) {
			AspectResult graph = _impl->prepareGraphLocked();
			if (!graph) return graph;
		}
		_impl->registrationClosed = true;
		_impl->stopRequested = false;
		_impl->startRequested = true;
		_impl->currentState = AspectState::Booting;
	}
	return _impl->notifyTask();
}

AspectResult Aspect::stop() {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (_impl->ending) return AspectResult::failure(AspectStatus::Busy, "aspect is ending");
		if (!_impl->initialized) return AspectResult::failure(AspectStatus::NotInitialized, "aspect is not initialized");
		if (_impl->currentState == AspectState::Ended) return AspectResult::failure(AspectStatus::Busy, "aspect has ended");
		if (_impl->currentState == AspectState::Idle || _impl->currentState == AspectState::Stopped) {
			if (_impl->startRequested) {
				_impl->startRequested = false;
				return AspectResult::success("aspect start cancelled");
			}
			return AspectResult::success("aspect stopped");
		}
		if (_impl->currentState == AspectState::Stopping || _impl->currentState == AspectState::Deinitializing) {
			return AspectResult::success("aspect stopping");
		}
		_impl->stopRequested = true;
	}
	return _impl->notifyTask();
}

AspectResult Aspect::end(uint32_t timeoutMs) {
	if (!_impl) return AspectResult::success("aspect ended");
	TaskHandle_t handle = nullptr;
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (!_impl->initialized) return AspectResult::success("aspect ended");
		handle = _impl->task.handle();
		if (handle != nullptr && handle == xTaskGetCurrentTaskHandle()) {
			return AspectResult::failure(AspectStatus::Busy, "end cannot be called from the Aspect task");
		}
		if (_impl->joinInProgress) return AspectResult::failure(AspectStatus::Busy, "aspect shutdown already has a joiner");
		_impl->joinInProgress = true;
		_impl->ending = true;
		_impl->stopRequested = true;
		_impl->startRequested = false;
		if (handle != nullptr) xTaskNotifyGive(handle);
	}

	const uint64_t startMs = aspectMillis();
	while (true) {
		{
			AspectLock lock(_impl->mutex);
			if (lock && _impl->taskExitReady) {
				// The worker holds no Aspect lock after publishing exit readiness.
				// Keep handle deletion serialized with notifications/diagnostics.
				_impl->task.reset();
				_impl->initialized = false;
				_impl->joinInProgress = false;
				_impl->currentState = AspectState::Ended;
				return AspectResult::success("aspect ended");
			}
		}
		if (timeoutMs > 0 && aspectMillis() - startMs >= timeoutMs) {
			AspectLock lock(_impl->mutex);
			if (lock) _impl->joinInProgress = false;
			return AspectResult::failure(AspectStatus::Timeout, "aspect end timed out");
		}
		vTaskDelay(waitTicks(kWaitPollMs));
	}
}

AspectResult Aspect::pause(const char *reason) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (_impl->ending) return AspectResult::failure(AspectStatus::Busy, "aspect is ending");
		if (!_impl->initialized) return AspectResult::failure(AspectStatus::NotInitialized, "aspect is not initialized");
		if (_impl->currentState == AspectState::Ended) return AspectResult::failure(AspectStatus::Busy, "aspect has ended");
		_impl->paused = true;
		copyText(_impl->pauseReason.data(), _impl->pauseReason.size(), reason);
	}
	return _impl->notifyTask();
}

AspectResult Aspect::resume() {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	{
		AspectLock lock(_impl->mutex);
		if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
		if (_impl->ending) return AspectResult::failure(AspectStatus::Busy, "aspect is ending");
		if (!_impl->initialized) return AspectResult::failure(AspectStatus::NotInitialized, "aspect is not initialized");
		if (_impl->currentState == AspectState::Ended) return AspectResult::failure(AspectStatus::Busy, "aspect has ended");
		_impl->paused = false;
		_impl->pauseReason.fill('\0');
	}
	return _impl->notifyTask();
}

bool Aspect::isPaused() {
	if (!_impl) return false;
	AspectLock lock(_impl->mutex);
	return lock && _impl->paused;
}

AspectState Aspect::state() {
	if (!_impl) return AspectState::Ended;
	AspectLock lock(_impl->mutex);
	return lock ? _impl->currentState : AspectState::Failed;
}

AspectDiag Aspect::getDiagnostics() {
	AspectDiag diag;
	if (!_impl) return diag;
	AspectLock lock(_impl->mutex);
	if (!lock) return diag;
	diag.nodeCount = _impl->nodes.size();
	for (const AspectNode &node : _impl->nodes) {
		if (node.initialized) diag.initializedCount++;
		if (node.started) diag.startedCount++;
		if (node.ready) diag.readyCount++;
		if (node.failed) diag.failedCount++;
		if (node.skipped) diag.skippedCount++;
	}
	diag.bootCount = _impl->bootCount;
	diag.rollbackCount = _impl->rollbackCount;
	diag.changeCount = _impl->changeCount;
	diag.stackHighWaterMarkBytes = _impl->stackHighWaterMarkBytes;
	diag.state = _impl->currentState;
	diag.requestedStackPlacement = _impl->config.memory.taskStack;
	diag.stackRegion = _impl->stackRegion;
	diag.allocationPlacement = _impl->config.memory.allocation;
	return diag;
}

void Aspect::onChange(AspectChangeCallback callback) {
	if (!_impl) return;
	std::shared_ptr<AspectChangeCallback> replacement;
	if (callback) {
		replacement = grasp::makeShared<AspectChangeCallback>(
		    grasp::Placement::Internal,
		    std::move(callback)
		);
	}
	AspectLock lock(_impl->mutex);
	if (lock) _impl->changeCallback.swap(replacement);
}

void Aspect::onReady(AspectReadyCallback callback) {
	if (!_impl) return;
	std::shared_ptr<AspectReadyCallback> replacement;
	if (callback) {
		replacement = grasp::makeShared<AspectReadyCallback>(
		    grasp::Placement::Internal,
		    std::move(callback)
		);
	}
	AspectLock lock(_impl->mutex);
	if (lock) _impl->readyCallback.swap(replacement);
}

void Aspect::onFailed(AspectFailedCallback callback) {
	if (!_impl) return;
	std::shared_ptr<AspectFailedCallback> replacement;
	if (callback) {
		replacement = grasp::makeShared<AspectFailedCallback>(
		    grasp::Placement::Internal,
		    std::move(callback)
		);
	}
	AspectLock lock(_impl->mutex);
	if (lock) _impl->failedCallback.swap(replacement);
}


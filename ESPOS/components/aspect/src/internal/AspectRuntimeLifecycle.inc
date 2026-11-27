	AspectResult runOneInitAction(bool &madeProgress) {
		madeProgress = false;
		for (size_t i = 0; i < nodes.size(); ++i) {
			AspectNodeState state;
			if (!getNodeState(i, state)) continue;
			if (state.type != AspectNodeType::Step || state.initialized || state.failed || state.skipped) continue;
			const DependencyState dependencies = dependencyState(i, true);
			if (dependencies == DependencyState::Waiting) continue;
			if (dependencies == DependencyState::SkipOptional) {
				{
					AspectLock lock(mutex);
					if (lock) nodes[i].skipped = true;
				}
				madeProgress = true;
				emitChange(AspectState::Booting, nodes[i].type, nodes[i].name.c_str(), "optional node skipped");
				return AspectResult::success();
			}
			if (dependencies == DependencyState::FailedRequired) {
				{
					AspectLock lock(mutex);
					if (lock) nodes[i].failed = true;
				}
				madeProgress = true;
				return AspectResult::failure(AspectStatus::DependencyFailed, "required dependency failed");
			}
			AspectNode &node = nodes[i];
			bool callbackSucceeded = false;
			AspectResult result = runLifecycleCallback(
			    i,
			    node.initCallback,
			    resolveTimeout(node, kInitTimeout),
			    AspectState::Booting,
			    "initializing step",
			    false,
			    &callbackSucceeded
			);
			madeProgress = true;
			if (callbackSucceeded) {
				AspectLock lock(mutex);
				if (lock) { nodes[i].initialized = true; initOrder.push_back(i); }
			}
			if (!result) {
				if (shouldStop() || isEnding()) return result;
				if (state.optional) {
					if (callbackSucceeded && node.deinitCallback) {
						(void)runLifecycleCallback(i, node.deinitCallback, resolveTimeout(node, kDeinitTimeout),
						    AspectState::Deinitializing, "deinitializing optional step", true);
					}
					{ AspectLock lock(mutex); if (lock) nodes[i].initialized = false; }
					return markOptionalFailure(i, result, AspectState::Booting);
				}
				AspectLock lock(mutex);
				if (lock) nodes[i].failed = true;
				return result;
			}
			return result;
		}
		return AspectResult::success();
	}

	AspectResult runOneReadinessAction(bool &madeProgress) {
		madeProgress = false;
		for (size_t i = 0; i < nodes.size(); ++i) {
			AspectNodeState state;
			if (!getNodeState(i, state)) continue;
			if (state.ready || state.failed || state.skipped) continue;
			const DependencyState dependencies = dependencyState(i, false);
			if (dependencies == DependencyState::Waiting) continue;
			if (dependencies == DependencyState::SkipOptional) {
				{
					AspectLock lock(mutex);
					if (lock) nodes[i].skipped = true;
				}
				madeProgress = true;
				emitChange(AspectState::Starting, nodes[i].type, nodes[i].name.c_str(), "optional node skipped");
				return AspectResult::success();
			}
			if (dependencies == DependencyState::FailedRequired) {
				{
					AspectLock lock(mutex);
					if (lock) nodes[i].failed = true;
				}
				madeProgress = true;
				return AspectResult::failure(AspectStatus::DependencyFailed, "required dependency failed");
			}
			AspectNode &node = nodes[i];
			if (state.type == AspectNodeType::Group) {
				AspectResult result = waitForGroup(i);
				madeProgress = true;
				if (result) {
					AspectLock lock(mutex);
					if (lock) nodes[i].ready = true;
					return result;
				}
				if (shouldStop() || isEnding()) return result;
				if (state.optional) return markOptionalFailure(i, result, AspectState::Starting);
				AspectLock lock(mutex);
				if (lock) nodes[i].failed = true;
				return result;
			}
			if (!state.initialized) continue;
			if (!state.hasStartCallback) {
				{
					AspectLock lock(mutex);
					if (lock) nodes[i].ready = true;
				}
				madeProgress = true;
				emitChange(AspectState::Starting, node.type, node.name.c_str(), "step ready");
				return AspectResult::success("step ready");
			}
			bool callbackSucceeded = false;
			AspectResult result = runLifecycleCallback(
			    i,
			    node.startCallback,
			    resolveTimeout(node, kStartTimeout),
			    AspectState::Starting,
			    "starting step",
			    false,
			    &callbackSucceeded
			);
			madeProgress = true;
			if (callbackSucceeded) {
				AspectLock lock(mutex);
				if (lock) { nodes[i].started = true; startOrder.push_back(i); }
			}
			if (!result) {
				if (shouldStop() || isEnding()) return result;
				if (state.optional) {
					if (callbackSucceeded && node.stopCallback) {
						(void)runLifecycleCallback(i, node.stopCallback, resolveTimeout(node, kStopTimeout),
						    AspectState::Stopping, "stopping optional step", true);
					}
					if (node.deinitCallback) {
						(void)runLifecycleCallback(
						    i,
						    node.deinitCallback,
						    resolveTimeout(node, kDeinitTimeout),
						    AspectState::Deinitializing,
						    "deinitializing optional step",
						    true
						);
					}
					{
						AspectLock lock(mutex);
						if (lock) { nodes[i].initialized = false; nodes[i].started = false; }
					}
					return markOptionalFailure(i, result, AspectState::Starting);
				}
				AspectLock lock(mutex);
				if (lock) nodes[i].failed = true;
				return result;
			}
			{
				AspectLock lock(mutex);
				if (lock) {
					nodes[i].ready = true;
				}
			}
			return result;
		}
		return AspectResult::success();
	}

	void stopStartedSteps() {
		for (auto it = startOrder.rbegin(); it != startOrder.rend(); ++it) {
			const size_t index = *it;
			AspectNodeState state;
			if (!getNodeState(index, state) || !state.started) continue;
			AspectNode &node = nodes[index];
			if (node.stopCallback) {
				(void)runLifecycleCallback(
				    index,
				    node.stopCallback,
				    resolveTimeout(node, kStopTimeout),
				    AspectState::Stopping,
				    "stopping step",
				    true
				);
			}
			AspectLock lock(mutex);
			if (lock) {
				nodes[index].started = false;
				nodes[index].ready = false;
			}
		}
		startOrder.clear();
	}

	void deinitInitializedSteps() {
		for (auto it = initOrder.rbegin(); it != initOrder.rend(); ++it) {
			const size_t index = *it;
			AspectNodeState state;
			if (!getNodeState(index, state) || !state.initialized) continue;
			AspectNode &node = nodes[index];
			if (node.deinitCallback) {
				(void)runLifecycleCallback(
				    index,
				    node.deinitCallback,
				    resolveTimeout(node, kDeinitTimeout),
				    AspectState::Deinitializing,
				    "deinitializing step",
				    true
				);
			}
			AspectLock lock(mutex);
			if (lock) {
				nodes[index].initialized = false;
				nodes[index].ready = false;
			}
		}
		initOrder.clear();
	}

	void resetGroups() {
		AspectLock lock(mutex);
		if (!lock) return;
		for (AspectNode &node : nodes) {
			if (node.type == AspectNodeType::Group) node.ready = false;
		}
	}

	AspectResult rollback() {
		{
			AspectLock lock(mutex);
			if (lock) rollbackCount++;
		}
		stopStartedSteps();
		deinitInitializedSteps();
		resetGroups();
		return AspectResult::success("rollback complete");
	}

	AspectResult runShutdown() {
		emitChange(AspectState::Stopping, AspectNodeType::None, nullptr, "aspect stopping");
		stopStartedSteps();
		deinitInitializedSteps();
		resetGroups();
		{
			AspectLock lock(mutex);
			if (lock) stopRequested = false;
		}
		emitChange(AspectState::Stopped, AspectNodeType::None, nullptr, "aspect stopped");
		return AspectResult::success("aspect stopped");
	}

	AspectResult runBoot() {
		{
			AspectLock lock(mutex);
			if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
			bootCount++;
		}
		resetRunState();
		emitChange(AspectState::Booting, AspectNodeType::None, nullptr, "aspect boot started");
		while (!allStepsInitialized() && !shouldStop() && !isEnding()) {
			bool madeProgress = false;
			AspectResult result = runOneInitAction(madeProgress);
			if (!result) {
				if (shouldStop() || isEnding()) return runShutdown();
				rollback();
				emitChange(AspectState::Failed, AspectNodeType::None, nullptr, result.message, result);
				emitFailed(result);
				return result;
			}
			if (!madeProgress) {
				AspectResult stalled = AspectResult::failure(AspectStatus::InternalError, "dependency graph stalled");
				rollback();
				emitChange(AspectState::Failed, AspectNodeType::None, nullptr, stalled.message, stalled);
				emitFailed(stalled);
				return stalled;
			}
		}
		if (shouldStop() || isEnding()) return runShutdown();
		emitChange(AspectState::Starting, AspectNodeType::None, nullptr, "aspect start/readiness started");
		while (!allNodesDone() && !shouldStop() && !isEnding()) {
			bool madeProgress = false;
			AspectResult result = runOneReadinessAction(madeProgress);
			if (!result) {
				if (shouldStop() || isEnding()) return runShutdown();
				rollback();
				emitChange(AspectState::Failed, AspectNodeType::None, nullptr, result.message, result);
				emitFailed(result);
				return result;
			}
			if (!madeProgress) {
				AspectResult stalled = AspectResult::failure(AspectStatus::InternalError, "dependency graph stalled");
				rollback();
				emitChange(AspectState::Failed, AspectNodeType::None, nullptr, stalled.message, stalled);
				emitFailed(stalled);
				return stalled;
			}
		}
		if (shouldStop() || isEnding()) return runShutdown();
		emitChange(AspectState::Ready, AspectNodeType::None, nullptr, "aspect ready");
		if (shouldStop() || isEnding()) return runShutdown();
		emitReady();
		if (shouldStop() || isEnding()) return runShutdown();
		return AspectResult::success("aspect ready");
	}

	void taskLoop() {
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		{
			AspectLock lock(mutex);
			if (lock) taskRunning = true;
		}
		while (!isEnding()) {
			ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
			if (isEnding()) break;
			bool localStop = false;
			bool localStart = false;
			{
				AspectLock lock(mutex);
				if (lock) {
					localStop = stopRequested;
					localStart = startRequested;
					startRequested = false;
					if (localStart && !localStop) currentState = AspectState::Booting;
				}
			}
			if (localStop) (void)runShutdown();
			if (localStart && !localStop) (void)runBoot();
		}
		if (shouldStop()) (void)runShutdown();
		{
			AspectLock lock(mutex);
			if (lock) {
				currentState = AspectState::Ended;
				stackHighWaterMarkBytes = task.stackHighWaterMarkBytes();
				stackRegion = task.stackRegion();
				taskRunning = false;
				taskExitReady = true;
			}
		}
		vTaskSuspend(nullptr);
		for (;;) vTaskDelay(portMAX_DELAY);
	}
};

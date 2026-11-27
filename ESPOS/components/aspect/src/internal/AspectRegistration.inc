AspectStepBuilder Aspect::addStep(const char *name, AspectCallback initCallback, AspectCallback deinitCallback) {
	if (!_impl) {
		return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed"));
	}
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::InternalError, "lock failed"));
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return AspectStepBuilder(this, 0, open);
	if (name == nullptr || name[0] == '\0') {
		return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::InvalidArgument, "node name is required"));
	}
	if (!initCallback) {
		return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::InvalidCallback, "init callback is required"));
	}
	if (_impl->nodes.size() >= _impl->config.maxNodes) {
		return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::TooManyNodes, "too many nodes"));
	}
	if (_impl->findNodeIndex(name) < _impl->nodes.size()) {
		return AspectStepBuilder(this, 0, AspectResult::failure(AspectStatus::DuplicateName, "duplicate node name"));
	}
	AspectNode node(_impl->config.memory.allocation);
	node.type = AspectNodeType::Step;
	node.name = name;
	node.dependencyNames.reserve(_impl->config.maxDependenciesPerNode);
	node.dependencies.reserve(_impl->config.maxDependenciesPerNode);
	node.initCallback = std::move(initCallback);
	node.deinitCallback = std::move(deinitCallback);
	_impl->nodes.push_back(std::move(node));
	_impl->graphPrepared = false;
	return AspectStepBuilder(this, _impl->nodes.size() - 1, AspectResult::success("step added"));
}

AspectGroupBuilder Aspect::addGroup(const char *name) {
	if (!_impl) {
		return AspectGroupBuilder(this, 0, AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed"));
	}
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectGroupBuilder(this, 0, AspectResult::failure(AspectStatus::InternalError, "lock failed"));
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return AspectGroupBuilder(this, 0, open);
	if (name == nullptr || name[0] == '\0') {
		return AspectGroupBuilder(this, 0, AspectResult::failure(AspectStatus::InvalidArgument, "node name is required"));
	}
	if (_impl->nodes.size() >= _impl->config.maxNodes) {
		return AspectGroupBuilder(this, 0, AspectResult::failure(AspectStatus::TooManyNodes, "too many nodes"));
	}
	if (_impl->findNodeIndex(name) < _impl->nodes.size()) {
		return AspectGroupBuilder(this, 0, AspectResult::failure(AspectStatus::DuplicateName, "duplicate node name"));
	}
	AspectNode node(_impl->config.memory.allocation);
	node.type = AspectNodeType::Group;
	node.name = name;
	node.dependencyNames.reserve(_impl->config.maxDependenciesPerNode);
	node.dependencies.reserve(_impl->config.maxDependenciesPerNode);
	_impl->nodes.push_back(std::move(node));
	_impl->graphPrepared = false;
	return AspectGroupBuilder(this, _impl->nodes.size() - 1, AspectResult::success("group added"));
}

AspectResult Aspect::addDependency(size_t index, const char *name) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size()) return AspectResult::failure(AspectStatus::InvalidArgument, "invalid node");
	if (name == nullptr || name[0] == '\0') {
		return AspectResult::failure(AspectStatus::InvalidArgument, "dependency name is required");
	}
	AspectNode &node = _impl->nodes[index];
	if (std::find(node.dependencyNames.begin(), node.dependencyNames.end(), name) != node.dependencyNames.end()) {
		return AspectResult::success("dependency already registered");
	}
	if (node.dependencyNames.size() >= _impl->config.maxDependenciesPerNode) {
		return AspectResult::failure(AspectStatus::TooManyDependencies, "too many dependencies");
	}
	if (std::find(node.dependencyNames.begin(), node.dependencyNames.end(), name) == node.dependencyNames.end()) {
		grasp::String dependency{grasp::Allocator<char>{node.allocationPlacement}};
		dependency = name;
		node.dependencyNames.push_back(std::move(dependency));
		_impl->graphPrepared = false;
	}
	return AspectResult::success("dependency added");
}

AspectResult Aspect::setOptional(size_t index) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size()) return AspectResult::failure(AspectStatus::InvalidArgument, "invalid node");
	_impl->nodes[index].optional = true;
	return AspectResult::success("node optional");
}

AspectResult Aspect::setStepStartCallbacks(size_t index, AspectCallback startCallback, AspectCallback stopCallback) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size() || _impl->nodes[index].type != AspectNodeType::Step) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid step");
	}
	if (!startCallback) return AspectResult::failure(AspectStatus::InvalidCallback, "start callback is required");
	_impl->nodes[index].startCallback = std::move(startCallback);
	_impl->nodes[index].stopCallback = std::move(stopCallback);
	return AspectResult::success("start callback added");
}

AspectResult Aspect::setStepTimeout(size_t index, uint8_t timeoutKind, uint32_t timeoutMs) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size() || _impl->nodes[index].type != AspectNodeType::Step) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid step");
	}
	AspectNode &node = _impl->nodes[index];
	switch (timeoutKind) {
	case kInitTimeout: node.hasInitTimeout = true; node.initTimeoutMs = timeoutMs; break;
	case kStartTimeout: node.hasStartTimeout = true; node.startTimeoutMs = timeoutMs; break;
	case kStopTimeout: node.hasStopTimeout = true; node.stopTimeoutMs = timeoutMs; break;
	case kDeinitTimeout: node.hasDeinitTimeout = true; node.deinitTimeoutMs = timeoutMs; break;
	default: return AspectResult::failure(AspectStatus::InvalidArgument, "invalid timeout kind");
	}
	return AspectResult::success("timeout set");
}

AspectResult Aspect::setGroupCondition(
    size_t index,
    AspectConditionCallback callback,
    uint32_t timeoutMs,
    bool hasTimeoutOverride
) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size() || _impl->nodes[index].type != AspectNodeType::Group) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid group");
	}
	if (!callback) return AspectResult::failure(AspectStatus::InvalidCallback, "condition callback is required");
	AspectNode &node = _impl->nodes[index];
	node.conditionCallback = std::move(callback);
	node.hasGroupTimeout = hasTimeoutOverride;
	node.groupTimeoutMs = timeoutMs;
	return AspectResult::success("condition set");
}

AspectResult Aspect::setGroupPollInterval(size_t index, uint32_t intervalMs) {
	if (!_impl) return AspectResult::failure(AspectStatus::OutOfMemory, "aspect allocation failed");
	AspectLock lock(_impl->mutex);
	if (!lock) return AspectResult::failure(AspectStatus::InternalError, "lock failed");
	AspectResult open = _impl->validateRegistrationOpen();
	if (!open) return open;
	if (index >= _impl->nodes.size() || _impl->nodes[index].type != AspectNodeType::Group) {
		return AspectResult::failure(AspectStatus::InvalidArgument, "invalid group");
	}
	_impl->nodes[index].hasPollInterval = true;
	_impl->nodes[index].pollIntervalMs = intervalMs;
	return AspectResult::success("poll interval set");
}

const char *Aspect::statusToString(AspectStatus status) const {
	switch (status) {
	case AspectStatus::Ok: return "Ok";
	case AspectStatus::NotInitialized: return "NotInitialized";
	case AspectStatus::AlreadyInitialized: return "AlreadyInitialized";
	case AspectStatus::InvalidArgument: return "InvalidArgument";
	case AspectStatus::OutOfMemory: return "OutOfMemory";
	case AspectStatus::TaskCreateFailed: return "TaskCreateFailed";
	case AspectStatus::TooManyNodes: return "TooManyNodes";
	case AspectStatus::TooManyDependencies: return "TooManyDependencies";
	case AspectStatus::DuplicateName: return "DuplicateName";
	case AspectStatus::MissingDependency: return "MissingDependency";
	case AspectStatus::CircularDependency: return "CircularDependency";
	case AspectStatus::InvalidCallback: return "InvalidCallback";
	case AspectStatus::RegistrationClosed: return "RegistrationClosed";
	case AspectStatus::Busy: return "Busy";
	case AspectStatus::Timeout: return "Timeout";
	case AspectStatus::CallbackFailed: return "CallbackFailed";
	case AspectStatus::DependencyFailed: return "DependencyFailed";
	case AspectStatus::InternalError: return "InternalError";
	default: return "Unknown";
	}
}

const char *Aspect::stateToString(AspectState state) const {
	switch (state) {
	case AspectState::Idle: return "Idle";
	case AspectState::Booting: return "Booting";
	case AspectState::Starting: return "Starting";
	case AspectState::Ready: return "Ready";
	case AspectState::Paused: return "Paused";
	case AspectState::Stopping: return "Stopping";
	case AspectState::Deinitializing: return "Deinitializing";
	case AspectState::Stopped: return "Stopped";
	case AspectState::Failed: return "Failed";
	case AspectState::Ended: return "Ended";
	default: return "Unknown";
	}
}

const char *Aspect::nodeTypeToString(AspectNodeType type) const {
	switch (type) {
	case AspectNodeType::Step: return "Step";
	case AspectNodeType::Group: return "Group";
	case AspectNodeType::None: return "None";
	default: return "Unknown";
	}
}

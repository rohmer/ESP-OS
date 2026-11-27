AspectResult AspectResult::success(const char *message) {
	return AspectResult{true, AspectStatus::Ok, message != nullptr ? message : "ok"};
}

AspectResult AspectResult::failure(AspectStatus status, const char *message) {
	return AspectResult{false, status, message != nullptr ? message : "error"};
}

AspectStepBuilder::AspectStepBuilder(Aspect *aspect, size_t index, AspectResult result)
    : _aspect(aspect), _index(index), _result(result) {}

AspectStepBuilder &AspectStepBuilder::depends(const char *name) {
	if (_result && _aspect != nullptr) _result = _aspect->addDependency(_index, name);
	return *this;
}

AspectStepBuilder &AspectStepBuilder::depends(std::initializer_list<const char *> names) {
	for (const char *name : names) {
		depends(name);
		if (!_result) break;
	}
	return *this;
}

AspectStepBuilder &AspectStepBuilder::optional() {
	if (_result && _aspect != nullptr) _result = _aspect->setOptional(_index);
	return *this;
}

AspectStepBuilder &AspectStepBuilder::initTimeout(uint32_t timeoutMs) {
	if (_result && _aspect != nullptr) _result = _aspect->setStepTimeout(_index, kInitTimeout, timeoutMs);
	return *this;
}

AspectStepBuilder &AspectStepBuilder::startTimeout(uint32_t timeoutMs) {
	if (_result && _aspect != nullptr) _result = _aspect->setStepTimeout(_index, kStartTimeout, timeoutMs);
	return *this;
}

AspectStepBuilder &AspectStepBuilder::stopTimeout(uint32_t timeoutMs) {
	if (_result && _aspect != nullptr) _result = _aspect->setStepTimeout(_index, kStopTimeout, timeoutMs);
	return *this;
}

AspectStepBuilder &AspectStepBuilder::deinitTimeout(uint32_t timeoutMs) {
	if (_result && _aspect != nullptr) _result = _aspect->setStepTimeout(_index, kDeinitTimeout, timeoutMs);
	return *this;
}

AspectResult AspectStepBuilder::setStartCallbacks(AspectCallback startCallback, AspectCallback stopCallback) {
	if (_aspect == nullptr) return AspectResult::failure(AspectStatus::InternalError, "builder is not attached");
	return _aspect->setStepStartCallbacks(_index, std::move(startCallback), std::move(stopCallback));
}

AspectGroupBuilder::AspectGroupBuilder(Aspect *aspect, size_t index, AspectResult result)
    : _aspect(aspect), _index(index), _result(result) {}

AspectGroupBuilder &AspectGroupBuilder::depends(const char *name) {
	if (_result && _aspect != nullptr) _result = _aspect->addDependency(_index, name);
	return *this;
}

AspectGroupBuilder &AspectGroupBuilder::depends(std::initializer_list<const char *> names) {
	for (const char *name : names) {
		depends(name);
		if (!_result) break;
	}
	return *this;
}

AspectGroupBuilder &AspectGroupBuilder::optional() {
	if (_result && _aspect != nullptr) _result = _aspect->setOptional(_index);
	return *this;
}

AspectGroupBuilder &AspectGroupBuilder::condition(AspectConditionCallback callback) {
	if (_result && _aspect != nullptr) {
		_result = _aspect->setGroupCondition(_index, std::move(callback), 0, false);
	}
	return *this;
}

AspectGroupBuilder &AspectGroupBuilder::condition(AspectConditionCallback callback, uint32_t timeoutMs) {
	if (_result && _aspect != nullptr) {
		_result = _aspect->setGroupCondition(_index, std::move(callback), timeoutMs, true);
	}
	return *this;
}

AspectGroupBuilder &AspectGroupBuilder::conditionPollInterval(uint32_t intervalMs) {
	if (_result && _aspect != nullptr) _result = _aspect->setGroupPollInterval(_index, intervalMs);
	return *this;
}


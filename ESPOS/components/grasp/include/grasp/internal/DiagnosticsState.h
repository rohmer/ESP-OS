#pragma once

#include "../Diagnostics.h"

#include <cstddef>

namespace grasp::Internal {

#if GRASP_ENABLE_ADVANCED_DIAGNOSTICS
void recordAllocationAttempt(std::size_t sizeBytes, Placement placement) noexcept;
void recordAllocationResult(
	std::size_t sizeBytes,
	Placement placement,
	bool success,
	bool invalidRequest,
	Region region) noexcept;
#endif

} // namespace grasp::Internal

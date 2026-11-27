#pragma once

#include "Placement.h"

namespace grasp {

struct MemoryPolicy {
    // Value-local defaults for an owning library/component, not global allocator
    // configuration. A subsystem may tighten these for ISR/cache-off safety.
	Placement allocation{Placement::Default};
	Placement taskStack{Placement::Internal};
};

[[nodiscard]] constexpr bool validMemoryPolicy(const MemoryPolicy &policy) noexcept {
	return validPlacement(policy.allocation) && validPlacement(policy.taskStack);
}

} // namespace grasp

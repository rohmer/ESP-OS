#include <Grasp.h>

#include <cassert>
#include <type_traits>

static_assert(std::is_trivially_copyable_v<grasp::MemoryPolicy>);
static_assert(std::is_copy_constructible_v<grasp::MemoryPolicy>);
static_assert(std::is_copy_assignable_v<grasp::MemoryPolicy>);
static_assert(grasp::validMemoryPolicy(grasp::MemoryPolicy{}));

int main() {
	using grasp::MemoryPolicy;
	using grasp::Placement;

	const MemoryPolicy defaults{};
	assert(defaults.allocation == Placement::Default);
	assert(defaults.taskStack == Placement::Internal);
	assert(grasp::validMemoryPolicy(defaults));

	const MemoryPolicy explicitPolicy{
		.allocation = Placement::PreferExternal,
		.taskStack = Placement::RequireExternal,
	};
	assert(grasp::validMemoryPolicy(explicitPolicy));

	const MemoryPolicy invalidAllocation{
		.allocation = static_cast<Placement>(0xFF),
		.taskStack = Placement::Internal,
	};
	assert(!grasp::validMemoryPolicy(invalidAllocation));

	const MemoryPolicy invalidTaskStack{
		.allocation = Placement::Default,
		.taskStack = static_cast<Placement>(0xFF),
	};
	assert(!grasp::validMemoryPolicy(invalidTaskStack));
}

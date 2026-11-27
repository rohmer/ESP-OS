#include <Grasp.h>

#include <cstddef>
#include <type_traits>

static_assert(std::is_enum_v<grasp::Placement>);
static_assert(std::is_enum_v<grasp::Region>);
static_assert(std::is_enum_v<grasp::Capability>);
static_assert(std::is_trivially_copyable_v<grasp::MemoryPolicy>);
static_assert(grasp::validPlacement(grasp::Placement::Default));
static_assert(grasp::validPlacement(grasp::Placement::Internal));
static_assert(grasp::validPlacement(grasp::Placement::PreferExternal));
static_assert(grasp::validPlacement(grasp::Placement::RequireExternal));
static_assert(!grasp::validPlacement(static_cast<grasp::Placement>(0xFF)));
static_assert(grasp::validMemoryPolicy(grasp::MemoryPolicy{}));
static_assert(std::is_same_v<decltype(grasp::regionOf(nullptr)), grasp::Region>);
static_assert(noexcept(grasp::allocate(std::size_t{1}, grasp::Placement::Default)));
static_assert(noexcept(grasp::free(nullptr)));

int main() {
	using grasp::Capability;
	using grasp::Placement;
	using grasp::Region;

	grasp::AllocationRequest request{
		.sizeBytes = 64,
		.placement = Placement::Internal,
		.alignment = alignof(std::max_align_t),
		.capabilities = Capability::None,
	};
	if (request.placement != Placement::Internal) {
		return 1;
	}
	if (grasp::toString(Placement::PreferExternal) == nullptr) {
		return 2;
	}
	if (grasp::toString(Region::External) == nullptr) {
		return 3;
	}
	if (!grasp::hasCapability(Capability::Dma | Capability::Executable, Capability::Dma)) {
		return 4;
	}

	const grasp::MemoryPolicy policy{
		.allocation = Placement::PreferExternal,
		.taskStack = Placement::Internal,
	};
	if (!grasp::validMemoryPolicy(policy)) {
		return 5;
	}
	return 0;
}

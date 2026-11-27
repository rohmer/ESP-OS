#include <Grasp.h>

#include <cassert>
#include <cstdlib>

int main() {
	static_assert(!grasp::AdvancedDiagnosticsEnabled);
	assert(!grasp::advancedDiagnosticsEnabled());

	assert(grasp::regionOf(nullptr) == grasp::Region::Unknown);

	int stackValue = 0;
	assert(grasp::regionOf(&stackValue) == grasp::Region::Unknown);

	void *foreign = std::malloc(32);
	assert(foreign != nullptr);
	assert(grasp::regionOf(foreign) == grasp::Region::Unknown);
	std::free(foreign);

	void *owned = grasp::allocate(64, grasp::Placement::Internal);
	assert(owned != nullptr);
	assert(grasp::regionOf(owned) == grasp::Region::Unknown);
	grasp::free(owned);

	const auto disabled = grasp::allocationDiagnostics();
	assert(disabled.attempts == 0);
	assert(disabled.successes == 0);
	assert(disabled.failures == 0);
	assert(disabled.invalidRequests == 0);
	assert(disabled.preferredExternalFallbacks == 0);
	assert(disabled.requestedBytes == 0);
	assert(disabled.successfulBytes == 0);
	assert(disabled.failedBytes == 0);

	assert(grasp::supports(grasp::Placement::Default));
	assert(grasp::supports(grasp::Placement::Internal));
	assert(grasp::supports(grasp::Placement::PreferExternal));
	assert(!grasp::supports(grasp::Placement::RequireExternal));

	assert(!grasp::supports(grasp::Region::Unknown));
	assert(grasp::supports(grasp::Region::Internal));
	assert(!grasp::supports(grasp::Region::External));

	const auto internal = grasp::memoryStats(grasp::Region::Internal);
	assert(!internal.totalBytes.has_value());
	assert(!internal.freeBytes.has_value());
	assert(!internal.minimumFreeBytes.has_value());
	assert(!internal.largestFreeBlockBytes.has_value());
	assert(!internal.usedBytes.has_value());
	assert(!internal.peakUsedBytes.has_value());

	const auto external = grasp::memoryStats(grasp::Region::External);
	assert(!external.totalBytes.has_value());
	assert(!external.freeBytes.has_value());
	assert(!external.minimumFreeBytes.has_value());
	assert(!external.largestFreeBlockBytes.has_value());
	assert(!external.usedBytes.has_value());
	assert(!external.peakUsedBytes.has_value());

	return 0;
}

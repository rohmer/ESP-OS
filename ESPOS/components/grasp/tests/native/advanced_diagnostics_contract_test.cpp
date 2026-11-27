#include <Grasp.h>

#include <cassert>

int main() {
	static_assert(grasp::AdvancedDiagnosticsEnabled);
	assert(grasp::advancedDiagnosticsEnabled());

	grasp::resetAllocationDiagnostics();

	void *raw = grasp::allocate(32, grasp::Placement::Internal);
	assert(raw != nullptr);

	void *strictExternal = grasp::allocate(16, grasp::Placement::RequireExternal);
	assert(strictExternal == nullptr);

	void *invalid = grasp::allocate(0, grasp::Placement::Default);
	assert(invalid == nullptr);

	void *zeroed = grasp::calloc(2, 8, grasp::Placement::Internal);
	assert(zeroed != nullptr);

	raw = grasp::reallocate(raw, 64, grasp::Placement::Internal);
	assert(raw != nullptr);

	const auto total = grasp::allocationDiagnostics();
	assert(total.attempts == 5);
	assert(total.successes == 3);
	assert(total.failures == 2);
	assert(total.invalidRequests == 1);
	assert(total.preferredExternalFallbacks == 0);
	assert(total.requestedBytes == 128);
	assert(total.successfulBytes == 112);
	assert(total.failedBytes == 16);

	const auto internal = grasp::allocationDiagnostics(grasp::Placement::Internal);
	assert(internal.attempts == 3);
	assert(internal.successes == 3);
	assert(internal.failures == 0);
	assert(internal.requestedBytes == 112);
	assert(internal.successfulBytes == 112);

	const auto requiredExternal =
		grasp::allocationDiagnostics(grasp::Placement::RequireExternal);
	assert(requiredExternal.attempts == 1);
	assert(requiredExternal.failures == 1);
	assert(requiredExternal.failedBytes == 16);

	const auto defaultPlacement = grasp::allocationDiagnostics(grasp::Placement::Default);
	assert(defaultPlacement.attempts == 1);
	assert(defaultPlacement.failures == 1);
	assert(defaultPlacement.invalidRequests == 1);

	grasp::free(raw);
	grasp::free(zeroed);

	grasp::resetAllocationDiagnostics();
	assert(grasp::allocationDiagnostics().attempts == 0);
	return 0;
}

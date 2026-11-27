#include <Grasp.h>
#include <esp_heap_caps.h>

#include <cassert>

int main() {
	static_assert(grasp::AdvancedDiagnosticsEnabled);
	fake_heap_caps_reset();
	grasp::resetAllocationDiagnostics();

	void *external = grasp::allocate(64, grasp::Placement::PreferExternal);
	assert(external != nullptr);
	assert(grasp::regionOf(external) == grasp::Region::External);

	fake_heap_caps_fail_external = true;
	void *fallback = grasp::allocate(32, grasp::Placement::PreferExternal);
	assert(fallback != nullptr);
	assert(grasp::regionOf(fallback) == grasp::Region::Internal);

	void *requiredExternal = grasp::allocate(16, grasp::Placement::RequireExternal);
	assert(requiredExternal == nullptr);

	void *invalid = grasp::allocate(grasp::AllocationRequest{
		.sizeBytes = 8,
		.placement = grasp::Placement::Internal,
		.alignment = 3,
		.capabilities = grasp::Capability::None,
	});
	assert(invalid == nullptr);

	void *zeroed = grasp::calloc(2, 16, grasp::Placement::PreferExternal);
	assert(zeroed != nullptr);
	assert(grasp::regionOf(zeroed) == grasp::Region::Internal);

	const auto total = grasp::allocationDiagnostics();
	assert(total.attempts == 5);
	assert(total.successes == 3);
	assert(total.failures == 2);
	assert(total.invalidRequests == 1);
	assert(total.preferredExternalFallbacks == 2);
	assert(total.requestedBytes == 152);
	assert(total.successfulBytes == 128);
	assert(total.failedBytes == 24);

	const auto preferred = grasp::allocationDiagnostics(grasp::Placement::PreferExternal);
	assert(preferred.attempts == 3);
	assert(preferred.successes == 3);
	assert(preferred.failures == 0);
	assert(preferred.preferredExternalFallbacks == 2);
	assert(preferred.requestedBytes == 128);
	assert(preferred.successfulBytes == 128);

	grasp::free(external);
	grasp::free(fallback);
	grasp::free(zeroed);
	return 0;
}

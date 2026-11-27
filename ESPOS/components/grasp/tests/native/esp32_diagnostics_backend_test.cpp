#include <Grasp.h>
#include <esp_heap_caps.h>

#include <cassert>

int main() {
	fake_heap_caps_reset();

	assert(grasp::supports(grasp::Placement::Default));
	assert(grasp::supports(grasp::Placement::Internal));
	assert(grasp::supports(grasp::Placement::PreferExternal));
	assert(grasp::supports(grasp::Placement::RequireExternal));
	assert(!grasp::supports(grasp::Region::Unknown));
	assert(grasp::supports(grasp::Region::Internal));
	assert(grasp::supports(grasp::Region::External));

	void *internalPtr = grasp::allocate(64, grasp::Placement::Internal);
	void *externalPtr = grasp::allocate(64, grasp::Placement::RequireExternal);
	assert(internalPtr != nullptr);
	assert(externalPtr != nullptr);
	assert(grasp::regionOf(internalPtr) == grasp::Region::Internal);
	assert(grasp::regionOf(externalPtr) == grasp::Region::External);

	int foreign = 0;
	assert(grasp::regionOf(&foreign) == grasp::Region::Unknown);
	assert(grasp::regionOf(nullptr) == grasp::Region::Unknown);

	const auto internal = grasp::memoryStats(grasp::Region::Internal);
	assert(internal.totalBytes == fake_heap_caps_internal_total);
	assert(internal.freeBytes == fake_heap_caps_internal_free);
	assert(internal.minimumFreeBytes == fake_heap_caps_internal_minimum_free);
	assert(internal.largestFreeBlockBytes == fake_heap_caps_internal_largest);
	assert(internal.usedBytes == fake_heap_caps_internal_total - fake_heap_caps_internal_free);
	assert(
		internal.peakUsedBytes ==
		fake_heap_caps_internal_total - fake_heap_caps_internal_minimum_free);

	const auto external = grasp::memoryStats(grasp::Region::External);
	assert(external.totalBytes == fake_heap_caps_external_total);
	assert(external.freeBytes == fake_heap_caps_external_free);
	assert(external.minimumFreeBytes == fake_heap_caps_external_minimum_free);
	assert(external.largestFreeBlockBytes == fake_heap_caps_external_largest);
	assert(external.usedBytes == fake_heap_caps_external_total - fake_heap_caps_external_free);
	assert(
		external.peakUsedBytes ==
		fake_heap_caps_external_total - fake_heap_caps_external_minimum_free);

	fake_heap_caps_external_total = 0;
	assert(!grasp::supports(grasp::Placement::RequireExternal));
	assert(!grasp::supports(grasp::Region::External));
	const auto unavailable = grasp::memoryStats(grasp::Region::External);
	assert(!unavailable.totalBytes.has_value());
	assert(!unavailable.freeBytes.has_value());
	assert(!unavailable.minimumFreeBytes.has_value());
	assert(!unavailable.largestFreeBlockBytes.has_value());
	assert(!unavailable.usedBytes.has_value());
	assert(!unavailable.peakUsedBytes.has_value());

	grasp::free(internalPtr);
	grasp::free(externalPtr);
	return 0;
}

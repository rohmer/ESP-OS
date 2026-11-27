#pragma once

#include "../Allocation.h"

#if !__has_include(<ArduinoJson.h>)
#error "grasp ArduinoJson integration requires ArduinoJson 7"
#endif

#include <ArduinoJson.h>

#if ARDUINOJSON_VERSION_MAJOR != 7
#error "grasp ArduinoJson integration requires ArduinoJson major version 7"
#endif

namespace grasp::ArduinoJson {

// Fallible ArduinoJson 7 allocator. Keep this object alive until all documents
// using it have been destroyed; inspect JsonDocument::overflowed() for failures.
class Allocator final : public ::ArduinoJson::Allocator {
public:
	explicit Allocator(Placement placement = Placement::Default) noexcept : placement_(placement) {}

	void *allocate(std::size_t size) override {
		return grasp::allocate(size, placement_);
	}

	void deallocate(void *pointer) override {
		grasp::free(pointer);
	}

	void *reallocate(void *pointer, std::size_t newSize) override {
		return grasp::reallocate(pointer, newSize, placement_);
	}

	[[nodiscard]] Placement placement() const noexcept {
		return placement_;
	}

private:
	Placement placement_{Placement::Default};
};

} // namespace grasp::ArduinoJson

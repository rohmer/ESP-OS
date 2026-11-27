#include <Grasp.h>

struct Value {
	explicit Value(int value) noexcept : value(value) {}
	~Value() noexcept = default;

	int value;
};

int main() {
	auto *raw = grasp::allocate(128, grasp::Placement::Internal);
	if (raw == nullptr) {
		return 1;
	}
	grasp::free(raw);

	grasp::Buffer buffer{256, grasp::Placement::Internal};
	if (buffer.empty() || buffer.data() == nullptr || buffer.size() != 256) {
		return 2;
	}

	auto value = grasp::makeUnique<Value>(grasp::Placement::Internal, 42);
	if (!value || value->value != 42) {
		return 3;
	}

	return 0;
}

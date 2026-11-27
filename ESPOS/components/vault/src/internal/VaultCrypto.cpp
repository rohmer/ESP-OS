#include "VaultCrypto.h"

namespace vault::internal {

uint32_t iterationsForCost(uint8_t cost) {
	if (cost < VAULT_MIN_COST || cost > VAULT_MAX_COST) return 0;
	return uint32_t{1000} << (cost - VAULT_MIN_COST);
}

bool constantTimeEqual(const uint8_t *left, const uint8_t *right, size_t size) {
	if (left == nullptr || right == nullptr) {
		return false;
	}

	// Prevent replacing this accumulation with an early-exit memcmp. Every
	// byte is read; this implementation is not a hardware timing proof.
	volatile uint8_t diff = 0;
	for (size_t i = 0; i < size; i++) {
		diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(left[i] ^ right[i]));
	}
	return diff == 0;
}

void secureZero(void *data, size_t size) {
	if (data == nullptr) {
		return;
	}

	volatile uint8_t *cursor = static_cast<volatile uint8_t *>(data);
	while (size-- > 0) {
		*cursor++ = 0;
	}
}

} // namespace vault::internal

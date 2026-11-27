#pragma once

#include "Vault.h"

#include <cstddef>
#include <cstdint>

namespace vault::internal {

struct HmacSha256Context;

// The v1 work-factor mapping is part of the stored-record contract. Invalid
// costs return zero instead of shifting by an unbounded attacker-chosen count.
uint32_t iterationsForCost(uint8_t cost);

// OS CSPRNG on native backends. ESP requires the explicit application callback
// handled by Vault.cpp and this fallback returns EntropyFailed.
VaultResult randomBytes(uint8_t *output, size_t outputSize);
VaultResult pbkdf2Sha256(
    const uint8_t *password,
    size_t passwordSize,
    const uint8_t *salt,
    size_t saltSize,
    uint32_t iterations,
    uint8_t *output,
    size_t outputSize
);

VaultResult hmacSha256Create(
    HmacSha256Context *&context, const uint8_t *key, size_t keySize, grasp::Placement placement
);
// Contexts are keyed, reusable, and single-owner. Callers serialize access;
// separate cooperative operations use separate contexts. Provider-owned
// storage follows the provider's release contract; outer storage uses grasp.
VaultResult hmacSha256Digest(
    HmacSha256Context *context,
    const uint8_t *input,
    size_t inputSize,
    uint8_t *output,
    size_t outputSize
);
// Wipes owned key/context storage, releases provider resources and clears the
// caller's pointer; repeated destruction of a null context is harmless.
void hmacSha256Destroy(HmacSha256Context *&context);

bool constantTimeEqual(const uint8_t *left, const uint8_t *right, size_t size);
void secureZero(void *data, size_t size);
const char *cryptoBackendName();

} // namespace vault::internal

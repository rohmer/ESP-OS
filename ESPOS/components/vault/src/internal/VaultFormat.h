#pragma once

#include "Vault.h"

#include <cstddef>
#include <cstdint>

namespace vault::internal {

struct VaultParsedValue {
	uint8_t cost = 0;
	uint8_t salt[VAULT_RAW_SALT_LENGTH] = {};
	uint8_t hash[VAULT_RAW_HASH_LENGTH] = {};
	bool hasHash = false;
};

VaultResult
encodeSalt(uint8_t cost, const uint8_t *salt, char *output, size_t outputSize, size_t &written);
VaultResult encodeHash(
    uint8_t cost,
    const uint8_t *salt,
    const uint8_t *hash,
    char *output,
    size_t outputSize,
    size_t &written
);
VaultResult parseSalt(const char *encodedSalt, VaultParsedValue &parsed);
VaultResult parseHash(const char *encodedHash, VaultParsedValue &parsed);

} // namespace vault::internal

#pragma once

#include "Vault.h"

#include <cstddef>
#include <cstdint>

namespace vault::internal {

/// Saturates to SIZE_MAX when encoded size is not representable. Encoding
/// additionally needs one byte for NUL and rejects that saturated value.
size_t base64UrlEncodedLength(size_t inputSize);
VaultResult base64UrlEncode(
    const uint8_t *input, size_t inputSize, char *output, size_t outputSize, size_t &written
);
VaultResult base64UrlDecode(
    const char *input, size_t inputSize, uint8_t *output, size_t outputSize, size_t &written
);

} // namespace vault::internal

#include "VaultFormat.h"
#include "VaultBase64Url.h"

#include <cstdio>
#include <cstring>

namespace {
constexpr char kPrefix[] = "$vault$v1$c";
constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
constexpr size_t kSaltLength = 22;
constexpr size_t kHashLength = 43;
constexpr size_t kMaximumSaltRecord = kPrefixLength + 2 + 1 + kSaltLength;
constexpr size_t kMaximumHashRecord = kMaximumSaltRecord + 1 + kHashLength;

bool startsWith(const char* value, size_t length, const char* prefix) {
    const auto prefixLength = std::strlen(prefix); // Only trusted literals.
    return length >= prefixLength && std::memcmp(value, prefix, prefixLength) == 0;
}

bool canonicalCost(const char* begin, size_t length, uint8_t& cost) {
    if (length == 0 || length > 2 || begin[0] == '0') return false;
    unsigned value = 0;
    for (size_t i = 0; i < length; ++i) {
        if (begin[i] < '0' || begin[i] > '9') return false;
        value = value * 10 + static_cast<unsigned>(begin[i] - '0');
    }
    cost = static_cast<uint8_t>(value);
    return true;
}

vault::VaultResult parseEncoded(
    const char* input, bool requireHash, vault::internal::VaultParsedValue& parsed) {
    using namespace vault;
    using namespace vault::internal;
    parsed = {};
    const auto invalid = requireHash ? VaultCode::InvalidHash : VaultCode::InvalidSalt;
    if (!input) return VaultResult::failure(invalid, "encoded value is required");
    const auto maximum = requireHash ? kMaximumHashRecord : kMaximumSaltRecord;
    size_t length = 0;
    while (length <= maximum && input[length] != '\0') ++length;
    if (length == 0 || length > maximum) {
        return VaultResult::failure(invalid, "encoded value length is invalid");
    }
    if (!startsWith(input, length, "$vault$")) {
        return VaultResult::failure(VaultCode::UnsupportedAlgorithm, "unsupported hash algorithm");
    }
    if (!startsWith(input, length, "$vault$v1$")) {
        return VaultResult::failure(VaultCode::UnsupportedVersion, "unsupported vault hash version");
    }
    if (!startsWith(input, length, kPrefix)) {
        return VaultResult::failure(invalid, "invalid vault hash format");
    }
    VaultParsedValue candidate{};
    const char* costStart = input + kPrefixLength;
    const char* costEnd = static_cast<const char*>(
        std::memchr(costStart, '$', length - kPrefixLength));
    if (!costEnd || !canonicalCost(costStart, static_cast<size_t>(costEnd - costStart), candidate.cost)) {
        return VaultResult::failure(invalid, "cost must be canonical decimal");
    }
    if (candidate.cost < VAULT_MIN_COST || candidate.cost > VAULT_MAX_COST) {
        return VaultResult::failure(VaultCode::InvalidCost, "cost is outside the supported range");
    }
    const char* saltStart = costEnd + 1;
    const size_t expectedTail = kSaltLength + (requireHash ? 1 + kHashLength : 0);
    const size_t actualTail = length - static_cast<size_t>(saltStart - input);
    if (actualTail != expectedTail || (requireHash && saltStart[kSaltLength] != '$')) {
        return VaultResult::failure(invalid, "encoded salt/hash length is invalid");
    }
    size_t written = 0;
    auto result = base64UrlDecode(saltStart, kSaltLength, candidate.salt, sizeof(candidate.salt), written);
    if (!result || written != VAULT_RAW_SALT_LENGTH) {
        return VaultResult::failure(invalid, "salt encoding is invalid");
    }
    if (requireHash) {
        result = base64UrlDecode(saltStart + kSaltLength + 1, kHashLength,
            candidate.hash, sizeof(candidate.hash), written);
        if (!result || written != VAULT_RAW_HASH_LENGTH) {
            return VaultResult::failure(invalid, "hash encoding is invalid");
        }
        candidate.hasHash = true;
    }
    parsed = candidate;
    return VaultResult::success();
}

void emptyOutput(char* output, size_t outputSize) {
    if (output && outputSize) output[0] = '\0';
}
} // namespace

namespace vault::internal {
VaultResult encodeSalt(
    uint8_t cost, const uint8_t* salt, char* output, size_t outputSize, size_t& written) {
    written = 0;
    emptyOutput(output, outputSize);
    if (!salt || !output) return VaultResult::failure(VaultCode::InvalidArgument, "salt output is required");
    if (cost < VAULT_MIN_COST || cost > VAULT_MAX_COST) {
        return VaultResult::failure(VaultCode::InvalidCost, "cost is outside the supported range");
    }
    const size_t required = kPrefixLength + (cost < 10 ? 1 : 2) + 1 + kSaltLength;
    if (outputSize <= required) {
        return VaultResult::failure(VaultCode::BufferTooSmall, "salt output buffer is too small");
    }
    char encodedSalt[kSaltLength + 1]{};
    size_t ignored = 0;
    auto result = base64UrlEncode(salt, VAULT_RAW_SALT_LENGTH, encodedSalt, sizeof(encodedSalt), ignored);
    if (!result) return result;
    const int count = std::snprintf(output, outputSize, "%s%u$%s", kPrefix,
        static_cast<unsigned>(cost), encodedSalt);
    if (count < 0 || static_cast<size_t>(count) != required) {
        emptyOutput(output, outputSize);
        return VaultResult::failure(VaultCode::InternalError, "failed to encode salt");
    }
    written = static_cast<size_t>(count);
    return VaultResult::success();
}

VaultResult encodeHash(uint8_t cost, const uint8_t* salt, const uint8_t* hash,
    char* output, size_t outputSize, size_t& written) {
    written = 0;
    emptyOutput(output, outputSize);
    if (!salt || !hash || !output) {
        return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
    }
    if (cost < VAULT_MIN_COST || cost > VAULT_MAX_COST) {
        return VaultResult::failure(VaultCode::InvalidCost, "cost is outside the supported range");
    }
    const size_t required = kPrefixLength + (cost < 10 ? 1 : 2) + 1 + kSaltLength + 1 + kHashLength;
    if (outputSize <= required) {
        return VaultResult::failure(VaultCode::BufferTooSmall, "hash output buffer is too small");
    }
    char encodedSalt[kSaltLength + 1]{};
    char encodedHash[kHashLength + 1]{};
    size_t ignored = 0;
    auto result = base64UrlEncode(salt, VAULT_RAW_SALT_LENGTH, encodedSalt, sizeof(encodedSalt), ignored);
    if (!result) return result;
    result = base64UrlEncode(hash, VAULT_RAW_HASH_LENGTH, encodedHash, sizeof(encodedHash), ignored);
    if (!result) return result;
    const int count = std::snprintf(output, outputSize, "%s%u$%s$%s", kPrefix,
        static_cast<unsigned>(cost), encodedSalt, encodedHash);
    if (count < 0 || static_cast<size_t>(count) != required) {
        emptyOutput(output, outputSize);
        return VaultResult::failure(VaultCode::InternalError, "failed to encode hash");
    }
    written = static_cast<size_t>(count);
    return VaultResult::success();
}

VaultResult parseSalt(const char* encodedSalt, VaultParsedValue& parsed) {
    return parseEncoded(encodedSalt, false, parsed);
}
VaultResult parseHash(const char* encodedHash, VaultParsedValue& parsed) {
    return parseEncoded(encodedHash, true, parsed);
}
} // namespace vault::internal

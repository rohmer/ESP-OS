#include "Vault.h"

#include "internal/VaultCrypto.h"
#include "internal/VaultFormat.h"
#include "internal/VaultImpl.h"

#include <cstring>

namespace vault {

namespace {

VaultResult validateConfig(const VaultConfig &config) {
	if (!config.useConstantTimeCompare) {
		return VaultResult::failure(VaultCode::InvalidArgument, "constant-time comparison cannot be disabled");
	}
	if (!grasp::validMemoryPolicy(config.memory)) {
		return VaultResult::failure(VaultCode::InvalidArgument, "invalid memory policy");
	}
	if (config.memory.allocation == grasp::Placement::RequireExternal &&
	    !grasp::supports(grasp::Placement::RequireExternal)) {
		return VaultResult::failure(
		    VaultCode::AllocationFailed,
		    "required external memory is unavailable"
		);
	}
	if (config.minCost < VAULT_MIN_COST || config.maxCost > VAULT_MAX_COST ||
	    config.minCost > config.maxCost) {
		return VaultResult::failure(VaultCode::InvalidCost, "invalid cost range");
	}
	if (config.defaultCost < config.minCost || config.defaultCost > config.maxCost) {
		return VaultResult::failure(
		    VaultCode::InvalidCost,
		    "default cost is outside the configured range"
		);
	}
	if (config.maxPasswordLength == 0 || config.maxPasswordLength > VAULT_MAX_PASSWORD_LENGTH) {
		return VaultResult::failure(VaultCode::InvalidArgument, "invalid maximum password length");
	}
	return VaultResult::success();
}

VaultResult validateCost(const VaultConfig &config, uint8_t cost) {
	if (cost < config.minCost || cost > config.maxCost) {
		return VaultResult::failure(VaultCode::InvalidCost, "cost is outside the configured range");
	}
	return VaultResult::success();
}

VaultResult
validatePassword(const VaultConfig &config, const uint8_t *password, size_t passwordSize) {
	if (password == nullptr) {
		return VaultResult::failure(VaultCode::InvalidArgument, "password is required");
	}

	if (passwordSize > config.maxPasswordLength) {
		return VaultResult::failure(VaultCode::PasswordTooLong, "password is too long");
	}
	return VaultResult::success();
}

VaultResult boundedCStringLength(const char *password, size_t maxLen, size_t &length) {
	length = 0;

	if (password == nullptr) {
		return VaultResult::failure(VaultCode::InvalidArgument, "password is required");
	}

	while (length <= maxLen) {
		if (password[length] == '\0') {
			return VaultResult::success();
		}
		length++;
	}

	return VaultResult::failure(VaultCode::PasswordTooLong, "password is too long");
}

VaultResult ensureReady(const VaultImpl *impl) {
	if (impl == nullptr) {
		return VaultResult::failure(VaultCode::InternalError, "vault instance is unavailable");
	}
	if (!impl->initialized) {
		return VaultResult::failure(VaultCode::NotInitialized, "vault is not initialized");
	}
	return VaultResult::success();
}

void copyResult(VaultResult &target, const VaultResult &source) {
	target.code = source.code;
	target.message = source.message;
}

void clearOutput(char *output, size_t outputSize) {
	if (output != nullptr && outputSize != 0) output[0] = '\0';
}

bool overlaps(const void *input, size_t inputSize, const void *output, size_t outputSize) {
	if (!input || !output || inputSize == 0 || outputSize == 0) return false;
	const auto first = reinterpret_cast<uintptr_t>(input);
	const auto second = reinterpret_cast<uintptr_t>(output);
	// Subtraction avoids end-address overflow even for a malformed SIZE_MAX span.
	return first <= second ? second - first < inputSize : first - second < outputSize;
}

size_t stringSpan(const char *input, size_t maximum) {
	if (!input) return 0;
	size_t size = 0;
	while (size <= maximum && input[size] != '\0') ++size;
	return size <= maximum ? size + 1 : size;
}

bool stringOverlapsOutput(const char *input, size_t maximum, char *output, size_t outputSize) {
	return output && outputSize && overlaps(input, stringSpan(input, maximum), output, outputSize);
}

VaultResult overlapFailure() {
	return VaultResult::failure(VaultCode::InvalidArgument, "output must not overlap password or salt input");
}

VaultResult validateOutputSize(uint8_t cost, bool fullHash, size_t outputSize) {
	// Vault v1 salt records are 35/36 characters; hashes are 79/80, plus NUL.
	const size_t required = 11 + (cost < 10 ? 1 : 2) + 1 + 22 + (fullHash ? 44 : 0);
	if (outputSize <= required) {
		return VaultResult::failure(VaultCode::BufferTooSmall, "output buffer is too small");
	}
	return VaultResult::success();
}

VaultResult fillSalt(const VaultConfig &config, uint8_t *salt, size_t saltSize) {
	if (config.randomFill != nullptr) {
		if (config.randomFill(salt, saltSize, config.randomContext)) return VaultResult::success();
		internal::secureZero(salt, saltSize);
		return VaultResult::failure(VaultCode::EntropyFailed, "salt entropy callback failed");
	}
	return internal::randomBytes(salt, saltSize);
}

VaultResult deriveHash(
    const uint8_t *password, size_t passwordSize, uint8_t cost, const uint8_t *salt, uint8_t *hash
) {
	return internal::pbkdf2Sha256(
	    password,
	    passwordSize,
	    salt,
	    VAULT_RAW_SALT_LENGTH,
	    internal::iterationsForCost(cost),
	    hash,
	    VAULT_RAW_HASH_LENGTH
	);
}

VaultResult hashWithSalt(
    const VaultConfig &config,
    const uint8_t *password,
    size_t passwordSize,
    uint8_t cost,
    const uint8_t *salt,
    char *output,
    size_t outputSize
) {
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}

	VaultResult result = validatePassword(config, password, passwordSize);
	if (!result) {
		output[0] = '\0';
		return result;
	}
	result = validateCost(config, cost);
	if (!result) return result;
	result = validateOutputSize(cost, true, outputSize);
	if (!result) return result;

	uint8_t derived[VAULT_RAW_HASH_LENGTH] = {};
	result = deriveHash(password, passwordSize, cost, salt, derived);
	if (!result) {
		internal::secureZero(derived, sizeof(derived));
		output[0] = '\0';
		return result;
	}

	size_t written = 0;
	result = internal::encodeHash(cost, salt, derived, output, outputSize, written);
	internal::secureZero(derived, sizeof(derived));
	return result;
}

VaultResult genSaltToLocked(VaultImpl &impl, uint8_t cost, char *output, size_t outputSize) {
	VaultResult result = ensureReady(&impl);
	if (!result) {
		return result;
	}
	result = validateCost(impl.config, cost);
	if (!result) {
		return result;
	}
	result = validateOutputSize(cost, false, outputSize);
	if (!result) return result;

	uint8_t salt[VAULT_RAW_SALT_LENGTH] = {};
	result = fillSalt(impl.config, salt, sizeof(salt));
	if (!result) {
		internal::secureZero(salt, sizeof(salt));
		return result;
	}

	size_t written = 0;
	result = internal::encodeSalt(cost, salt, output, outputSize, written);
	internal::secureZero(salt, sizeof(salt));
	return result;
}

VaultResult hashToCostLocked(
    VaultImpl &impl,
    const uint8_t *password,
    size_t passwordSize,
    uint8_t cost,
    char *output,
    size_t outputSize
) {
	VaultResult result = ensureReady(&impl);
	if (!result) {
		return result;
	}
	result = validatePassword(impl.config, password, passwordSize);
	if (!result) {
		return result;
	}
	result = validateCost(impl.config, cost);
	if (!result) {
		return result;
	}
	result = validateOutputSize(cost, true, outputSize);
	if (!result) return result;

	uint8_t salt[VAULT_RAW_SALT_LENGTH] = {};
	result = fillSalt(impl.config, salt, sizeof(salt));
	if (!result) {
		internal::secureZero(salt, sizeof(salt));
		return result;
	}

	result = hashWithSalt(impl.config, password, passwordSize, cost, salt, output, outputSize);
	internal::secureZero(salt, sizeof(salt));
	return result;
}

VaultResult hashToSaltLocked(
    VaultImpl &impl,
    const uint8_t *password,
    size_t passwordSize,
    const char *encodedSalt,
    char *output,
    size_t outputSize
) {
	VaultResult result = ensureReady(&impl);
	if (!result) {
		return result;
	}

	result = validatePassword(impl.config, password, passwordSize);
	if (!result) {
		return result;
	}

	internal::VaultParsedValue parsed;
	result = internal::parseSalt(encodedSalt, parsed);
	if (!result) {
		return result;
	}
	result = validateCost(impl.config, parsed.cost);
	if (!result) {
		return result;
	}

	return hashWithSalt(
	    impl.config,
	    password,
	    passwordSize,
	    parsed.cost,
	    parsed.salt,
	    output,
	    outputSize
	);
}

VaultCompareResult compareLocked(
    VaultImpl &impl, const uint8_t *password, size_t passwordSize, const char *encodedHash
) {
	VaultCompareResult result;
	VaultResult base = ensureReady(&impl);
	if (!base) {
		copyResult(result, base);
		return result;
	}

	base = validatePassword(impl.config, password, passwordSize);
	if (!base) {
		copyResult(result, base);
		return result;
	}

	internal::VaultParsedValue parsed;
	base = internal::parseHash(encodedHash, parsed);
	if (!base) {
		copyResult(result, base);
		return result;
	}
	base = validateCost(impl.config, parsed.cost);
	if (!base) {
		copyResult(result, base);
		return result;
	}

	uint8_t derived[VAULT_RAW_HASH_LENGTH] = {};
	base = deriveHash(password, passwordSize, parsed.cost, parsed.salt, derived);
	if (!base) {
		copyResult(result, base);
		internal::secureZero(derived, sizeof(derived));
		return result;
	}

	result.match = internal::constantTimeEqual(derived, parsed.hash, sizeof(derived));
	internal::secureZero(derived, sizeof(derived));
	copyResult(result, VaultResult::success());
	return result;
}

bool needsRehashLocked(const VaultImpl &impl, const char *encodedHash, uint8_t targetCost) {
	if (!impl.initialized) {
		return true;
	}
	if (targetCost < impl.config.minCost || targetCost > impl.config.maxCost) {
		return true;
	}

	internal::VaultParsedValue parsed;
	VaultResult result = internal::parseHash(encodedHash, parsed);
	if (!result) {
		return true;
	}
	return parsed.cost < targetCost || parsed.cost < impl.config.minCost ||
	       parsed.cost > impl.config.maxCost;
}

} // namespace

Vault::Vault() : _impl(grasp::makeUnique<VaultImpl>(grasp::Placement::Internal)) {
}

Vault::~Vault() = default;

VaultResult Vault::init(const VaultConfig &config) {
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (config.useMutex && !_impl->mutex) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault mutex allocation failed");
	}

	VaultLock lock(_impl->mutex, config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}
	if (_impl->initialized) {
		return VaultResult::failure(VaultCode::AlreadyInitialized, "vault is already initialized");
	}

	VaultResult result = validateConfig(config);
	if (!result) {
		return result;
	}

	_impl->config = config;
	_impl->initialized = true;
	return VaultResult::success();
}

VaultResult Vault::deinit() {
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}
	if (!_impl->initialized) {
		return VaultResult::failure(VaultCode::NotInitialized, "vault is not initialized");
	}

	_impl->initialized = false;
	_impl->config = VaultConfig{};
	return VaultResult::success();
}

bool Vault::initialized() const {
	if (_impl == nullptr) {
		return false;
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return false;
	}
	return _impl->initialized;
}

VaultSaltResult Vault::genSalt() {
	VaultSaltResult result;
	copyResult(result, genSaltTo(result.value, sizeof(result.value)));
	return result;
}

VaultSaltResult Vault::genSalt(uint8_t cost) {
	VaultSaltResult result;
	copyResult(result, genSaltTo(cost, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const char *password) {
	VaultHashResult result;
	copyResult(result, hashTo(password, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const char *password, uint8_t cost) {
	VaultHashResult result;
	copyResult(result, hashTo(password, cost, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const char *password, const char *encodedSalt) {
	VaultHashResult result;
	copyResult(result, hashTo(password, encodedSalt, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const uint8_t *password, size_t passwordLen) {
	VaultHashResult result;
	copyResult(result, hashTo(password, passwordLen, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const uint8_t *password, size_t passwordLen, uint8_t cost) {
	VaultHashResult result;
	copyResult(result, hashTo(password, passwordLen, cost, result.value, sizeof(result.value)));
	return result;
}

VaultHashResult Vault::hash(const uint8_t *password, size_t passwordLen, const char *encodedSalt) {
	VaultHashResult result;
	copyResult(
	    result,
	    hashTo(password, passwordLen, encodedSalt, result.value, sizeof(result.value))
	);
	return result;
}

VaultResult Vault::genSaltTo(char *output, size_t outputSize) {
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "salt output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	return genSaltToLocked(*_impl, _impl->config.defaultCost, output, outputSize);
}

VaultResult Vault::genSaltTo(uint8_t cost, char *output, size_t outputSize) {
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "salt output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	return genSaltToLocked(*_impl, cost, output, outputSize);
}

VaultResult Vault::hashTo(const char *password, char *output, size_t outputSize) {
	if (stringOverlapsOutput(password, _impl ? _impl->config.maxPasswordLength : VAULT_MAX_PASSWORD_LENGTH, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	VaultResult result = ensureReady(_impl.get());
	if (!result) {
		return result;
	}

	size_t passwordSize = 0;
	result = boundedCStringLength(password, _impl->config.maxPasswordLength, passwordSize);
	if (!result) {
		return result;
	}

	return hashToCostLocked(
	    *_impl,
	    reinterpret_cast<const uint8_t *>(password),
	    passwordSize,
	    _impl->config.defaultCost,
	    output,
	    outputSize
	);
}

VaultResult Vault::hashTo(const char *password, uint8_t cost, char *output, size_t outputSize) {
	if (stringOverlapsOutput(password, _impl ? _impl->config.maxPasswordLength : VAULT_MAX_PASSWORD_LENGTH, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	VaultResult result = ensureReady(_impl.get());
	if (!result) {
		return result;
	}

	size_t passwordSize = 0;
	result = boundedCStringLength(password, _impl->config.maxPasswordLength, passwordSize);
	if (!result) {
		return result;
	}

	return hashToCostLocked(
	    *_impl,
	    reinterpret_cast<const uint8_t *>(password),
	    passwordSize,
	    cost,
	    output,
	    outputSize
	);
}

VaultResult
Vault::hashTo(const char *password, const char *encodedSalt, char *output, size_t outputSize) {
	if (stringOverlapsOutput(password, _impl ? _impl->config.maxPasswordLength : VAULT_MAX_PASSWORD_LENGTH, output, outputSize) ||
	    stringOverlapsOutput(encodedSalt, 36, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	VaultResult result = ensureReady(_impl.get());
	if (!result) {
		return result;
	}

	size_t passwordSize = 0;
	result = boundedCStringLength(password, _impl->config.maxPasswordLength, passwordSize);
	if (!result) {
		return result;
	}

	return hashToSaltLocked(
	    *_impl,
	    reinterpret_cast<const uint8_t *>(password),
	    passwordSize,
	    encodedSalt,
	    output,
	    outputSize
	);
}

VaultResult
Vault::hashTo(const uint8_t *password, size_t passwordLen, char *output, size_t outputSize) {
	if (overlaps(password, passwordLen, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	return hashToCostLocked(
	    *_impl,
	    password,
	    passwordLen,
	    _impl->config.defaultCost,
	    output,
	    outputSize
	);
}

VaultResult Vault::hashTo(
    const uint8_t *password, size_t passwordLen, uint8_t cost, char *output, size_t outputSize
) {
	if (overlaps(password, passwordLen, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	return hashToCostLocked(*_impl, password, passwordLen, cost, output, outputSize);
}

VaultResult Vault::hashTo(
    const uint8_t *password,
    size_t passwordLen,
    const char *encodedSalt,
    char *output,
    size_t outputSize
) {
	if (overlaps(password, passwordLen, output, outputSize) ||
	    stringOverlapsOutput(encodedSalt, 36, output, outputSize)) return overlapFailure();
	clearOutput(output, outputSize);
	if (_impl == nullptr) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (output == nullptr || outputSize == 0) {
		return VaultResult::failure(VaultCode::InvalidArgument, "hash output is required");
	}
	output[0] = '\0';

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}

	return hashToSaltLocked(*_impl, password, passwordLen, encodedSalt, output, outputSize);
}

VaultCompareResult Vault::compare(const char *password, const char *encodedHash) {
	VaultCompareResult result;
	if (_impl == nullptr) {
		copyResult(
		    result,
		    VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed")
		);
		return result;
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		copyResult(result, VaultResult::failure(VaultCode::InternalError, "failed to lock vault"));
		return result;
	}

	VaultResult base = ensureReady(_impl.get());
	if (!base) {
		copyResult(result, base);
		return result;
	}

	size_t passwordSize = 0;
	base = boundedCStringLength(password, _impl->config.maxPasswordLength, passwordSize);
	if (!base) {
		copyResult(result, base);
		return result;
	}

	return compareLocked(
	    *_impl,
	    reinterpret_cast<const uint8_t *>(password),
	    passwordSize,
	    encodedHash
	);
}

VaultCompareResult
Vault::compare(const uint8_t *password, size_t passwordLen, const char *encodedHash) {
	VaultCompareResult result;
	if (_impl == nullptr) {
		copyResult(
		    result,
		    VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed")
		);
		return result;
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		copyResult(result, VaultResult::failure(VaultCode::InternalError, "failed to lock vault"));
		return result;
	}

	return compareLocked(*_impl, password, passwordLen, encodedHash);
}

VaultRoundsResult Vault::getRounds(const char *encodedHash) {
	return getCost(encodedHash);
}

VaultRoundsResult Vault::getCost(const char *encodedHash) {
	VaultRoundsResult result;
	internal::VaultParsedValue parsed;
	VaultResult base = internal::parseHash(encodedHash, parsed);
	if (!base) {
		copyResult(result, base);
		return result;
	}
	result.value = parsed.cost;
	copyResult(result, VaultResult::success());
	return result;
}

VaultInfoResult Vault::getInfo(const char *encodedHash) {
	VaultInfoResult result;
	internal::VaultParsedValue parsed;
	VaultResult base = internal::parseHash(encodedHash, parsed);
	if (!base) {
		copyResult(result, base);
		return result;
	}

	std::strncpy(result.algorithm, "vault", sizeof(result.algorithm) - 1);
	std::strncpy(result.version, "v1", sizeof(result.version) - 1);
	result.cost = parsed.cost;
	copyResult(result, VaultResult::success());
	return result;
}

bool Vault::needsRehash(const char *encodedHash) const {
	if (_impl == nullptr) {
		return true;
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return true;
	}
	return needsRehashLocked(*_impl, encodedHash, _impl->config.defaultCost);
}

bool Vault::needsRehash(const char *encodedHash, uint8_t targetCost) const {
	if (_impl == nullptr) {
		return true;
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return true;
	}
	return needsRehashLocked(*_impl, encodedHash, targetCost);
}

VaultDiagnostics Vault::getDiagnostics() const {
	VaultDiagnostics diagnostics;
	if (!_impl) {
		return diagnostics;
	}

	diagnostics.implementationRegion = grasp::regionOf(_impl.get());
	diagnostics.mutexControlRegion = _impl->mutex.controlRegion();
	diagnostics.allocationPlacement = _impl->config.memory.allocation;
	diagnostics.mutexEnabled = _impl->config.useMutex;

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return diagnostics;
	}
	diagnostics.initialized = _impl->initialized;
	return diagnostics;
}

const char *Vault::codeToString(VaultCode code) const {
	switch (code) {
	case VaultCode::Ok:
		return "Ok";
	case VaultCode::NotInitialized:
		return "NotInitialized";
	case VaultCode::AlreadyInitialized:
		return "AlreadyInitialized";
	case VaultCode::InvalidArgument:
		return "InvalidArgument";
	case VaultCode::InvalidCost:
		return "InvalidCost";
	case VaultCode::InvalidSalt:
		return "InvalidSalt";
	case VaultCode::InvalidHash:
		return "InvalidHash";
	case VaultCode::PasswordTooLong:
		return "PasswordTooLong";
	case VaultCode::EntropyFailed:
		return "EntropyFailed";
	case VaultCode::HashFailed:
		return "HashFailed";
	case VaultCode::AllocationFailed:
		return "AllocationFailed";
	case VaultCode::BufferTooSmall:
		return "BufferTooSmall";
	case VaultCode::UnsupportedVersion:
		return "UnsupportedVersion";
	case VaultCode::UnsupportedAlgorithm:
		return "UnsupportedAlgorithm";
	case VaultCode::CryptoError:
		return "CryptoError";
	case VaultCode::InternalError:
		return "InternalError";
	}
	return "Unknown";
}

const char *Vault::cryptoBackendName() const {
	return internal::cryptoBackendName();
}

} // namespace vault

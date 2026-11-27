#include "Vault.h"

#include "internal/VaultCrypto.h"
#include "internal/VaultFormat.h"
#include "internal/VaultImpl.h"

#include <cstring>
#include <utility>

namespace vault {

struct VaultCompareOperationImpl {
	internal::HmacSha256Context *hmac = nullptr;
	grasp::Placement allocationPlacement = grasp::Placement::Internal;
	uint8_t password[VAULT_MAX_PASSWORD_LENGTH] = {};
	size_t passwordSize = 0;
	uint8_t salt[VAULT_RAW_SALT_LENGTH] = {};
	uint8_t expectedHash[VAULT_RAW_HASH_LENGTH] = {};
	uint8_t u[VAULT_RAW_HASH_LENGTH] = {};
	uint8_t accumulated[VAULT_RAW_HASH_LENGTH] = {};
	uint8_t derivedKeyBlock[VAULT_RAW_HASH_LENGTH] = {};
	uint32_t currentIteration = 0;
	uint32_t totalIterations = 0;
	uint32_t completedIterations = 0;
	uint32_t totalIterationsSnapshot = 0;
	bool terminalMatch = false;
	VaultStepStatus status = VaultStepStatus::Idle;
	VaultCode terminalCode = VaultCode::Ok;
	const char *terminalMessage = "ok";
};

namespace {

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

VaultResult validateCost(const VaultConfig &config, uint8_t cost) {
	if (cost < config.minCost || cost > config.maxCost) {
		return VaultResult::failure(VaultCode::InvalidCost, "cost is outside the configured range");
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

void clearSecrets(VaultCompareOperationImpl &impl) {
	internal::hmacSha256Destroy(impl.hmac);
	internal::secureZero(impl.password, sizeof(impl.password));
	internal::secureZero(impl.salt, sizeof(impl.salt));
	internal::secureZero(impl.expectedHash, sizeof(impl.expectedHash));
	internal::secureZero(impl.u, sizeof(impl.u));
	internal::secureZero(impl.accumulated, sizeof(impl.accumulated));
	internal::secureZero(impl.derivedKeyBlock, sizeof(impl.derivedKeyBlock));
	impl.passwordSize = 0;
	impl.currentIteration = 0;
	impl.totalIterations = 0;
}

void resetOperation(VaultCompareOperationImpl &impl) {
	clearSecrets(impl);
	impl.completedIterations = 0;
	impl.totalIterationsSnapshot = 0;
	impl.terminalMatch = false;
	impl.status = VaultStepStatus::Idle;
	impl.terminalCode = VaultCode::Ok;
	impl.terminalMessage = "ok";
}

VaultStepResult makeStepResult(const VaultCompareOperationImpl &impl) {
	VaultStepResult result;
	result.code = impl.terminalCode;
	result.message = impl.terminalMessage;
	result.status = impl.status;
	result.match = impl.terminalMatch;
	result.iterationsCompleted = impl.completedIterations;
	result.iterationsTotal = impl.totalIterationsSnapshot;
	return result;
}

VaultStepResult failOperation(VaultCompareOperationImpl &impl, VaultCode code, const char *message) {
	const uint32_t completed = impl.currentIteration;
	const uint32_t total = impl.totalIterationsSnapshot;
	clearSecrets(impl);
	impl.completedIterations = completed;
	impl.totalIterationsSnapshot = total;
	impl.terminalMatch = false;
	impl.status = VaultStepStatus::Failed;
	impl.terminalCode = code;
	impl.terminalMessage = message;
	return makeStepResult(impl);
}

VaultResult prepareLocked(
    VaultImpl &vault,
    VaultCompareOperationImpl &operation,
    const uint8_t *password,
    size_t passwordSize,
    const char *encodedHash
) {
	VaultResult result = ensureReady(&vault);
	if (!result) {
		return result;
	}
	result = validatePassword(vault.config, password, passwordSize);
	if (!result) {
		return result;
	}

	internal::VaultParsedValue parsed;
	result = internal::parseHash(encodedHash, parsed);
	if (!result) {
		internal::secureZero(&parsed, sizeof(parsed));
		return result;
	}
	result = validateCost(vault.config, parsed.cost);
	if (!result) {
		internal::secureZero(&parsed, sizeof(parsed));
		return result;
	}

	if (passwordSize != 0) {
		std::memcpy(operation.password, password, passwordSize);
	}
	operation.passwordSize = passwordSize;
	std::memcpy(operation.salt, parsed.salt, sizeof(operation.salt));
	std::memcpy(operation.expectedHash, parsed.hash, sizeof(operation.expectedHash));
	operation.totalIterations = internal::iterationsForCost(parsed.cost);
	operation.totalIterationsSnapshot = operation.totalIterations;
	internal::secureZero(&parsed, sizeof(parsed));
	return VaultResult::success();
}

VaultResult ensureOperationStorage(
    grasp::UniquePtr<VaultCompareOperationImpl> &storage, grasp::Placement placement
) {
	if (storage && storage->allocationPlacement == placement) {
		resetOperation(*storage);
		return VaultResult::success();
	}

	auto replacement = grasp::makeUnique<VaultCompareOperationImpl>(placement);
	if (!replacement) {
		return VaultResult::failure(
		    VaultCode::AllocationFailed,
		    "compare operation allocation failed"
		);
	}
	replacement->allocationPlacement = placement;

	if (storage) {
		clearSecrets(*storage);
	}
	storage = std::move(replacement);
	return VaultResult::success();
}

VaultResult initializeHmac(VaultCompareOperationImpl &operation) {
	VaultResult result = internal::hmacSha256Create(
	    operation.hmac,
	    operation.password,
	    operation.passwordSize,
	    operation.allocationPlacement
	);
	if (!result) {
		const uint32_t total = operation.totalIterationsSnapshot;
		clearSecrets(operation);
		operation.totalIterationsSnapshot = total;
		operation.status = VaultStepStatus::Failed;
		operation.terminalCode = result.code;
		operation.terminalMessage = result.message;
		return result;
	}

	operation.status = VaultStepStatus::InProgress;
	operation.terminalCode = VaultCode::Ok;
	operation.terminalMessage = "compare operation in progress";
	return VaultResult::success();
}

} // namespace

VaultCompareOperation::VaultCompareOperation() = default;

VaultCompareOperation::~VaultCompareOperation() {
	if (_impl != nullptr) {
		clearSecrets(*_impl);
	}
}

VaultStepResult VaultCompareOperation::step(uint32_t iterationBudget) {
	VaultStepResult result;
	if (_impl == nullptr) {
		result.code = VaultCode::NotInitialized;
		result.message = "compare operation has not been started";
		result.status = VaultStepStatus::Failed;
		return result;
	}

	VaultCompareOperationImpl &impl = *_impl;
	if (impl.status != VaultStepStatus::InProgress) {
		if (impl.status == VaultStepStatus::Idle) {
			result.code = VaultCode::NotInitialized;
			result.message = "compare operation has not been started";
			result.status = VaultStepStatus::Failed;
			return result;
		}
		return makeStepResult(impl);
	}
	if (iterationBudget == 0) {
		return failOperation(
		    impl,
		    VaultCode::InvalidArgument,
		    "iteration budget must be greater than zero"
		);
	}

	uint32_t completedThisStep = 0;
	while (completedThisStep < iterationBudget && impl.currentIteration < impl.totalIterations) {
		VaultResult cryptoResult;
		if (impl.currentIteration == 0) {
			uint8_t firstInput[VAULT_RAW_SALT_LENGTH + 4] = {};
			std::memcpy(firstInput, impl.salt, VAULT_RAW_SALT_LENGTH);
			firstInput[VAULT_RAW_SALT_LENGTH + 3] = 1;
			cryptoResult = internal::hmacSha256Digest(
			    impl.hmac,
			    firstInput,
			    sizeof(firstInput),
			    impl.u,
			    sizeof(impl.u)
			);
			internal::secureZero(firstInput, sizeof(firstInput));
			if (cryptoResult) {
				std::memcpy(impl.accumulated, impl.u, sizeof(impl.accumulated));
				std::memcpy(impl.derivedKeyBlock, impl.u, sizeof(impl.derivedKeyBlock));
			}
		} else {
			uint8_t nextU[VAULT_RAW_HASH_LENGTH] = {};
			cryptoResult =
			    internal::hmacSha256Digest(impl.hmac, impl.u, sizeof(impl.u), nextU, sizeof(nextU));
			if (cryptoResult) {
				std::memcpy(impl.u, nextU, sizeof(impl.u));
				for (size_t i = 0; i < sizeof(impl.accumulated); i++) {
					impl.accumulated[i] ^= impl.u[i];
				}
				std::memcpy(impl.derivedKeyBlock, impl.accumulated, sizeof(impl.derivedKeyBlock));
			}
			internal::secureZero(nextU, sizeof(nextU));
		}

		if (!cryptoResult) {
			return failOperation(impl, cryptoResult.code, cryptoResult.message);
		}
		impl.currentIteration++;
		impl.completedIterations = impl.currentIteration;
		completedThisStep++;
	}

	if (impl.currentIteration < impl.totalIterations) {
		impl.terminalMessage = "compare operation in progress";
		return makeStepResult(impl);
	}

	const bool match = internal::constantTimeEqual(
	    impl.derivedKeyBlock, impl.expectedHash, sizeof(impl.derivedKeyBlock));
	const uint32_t total = impl.totalIterationsSnapshot;
	clearSecrets(impl);
	impl.completedIterations = total;
	impl.totalIterationsSnapshot = total;
	impl.terminalMatch = match;
	impl.status = VaultStepStatus::Complete;
	impl.terminalCode = VaultCode::Ok;
	impl.terminalMessage = "compare operation complete";
	return makeStepResult(impl);
}

VaultResult VaultCompareOperation::cancel() {
	if (_impl == nullptr) {
		return VaultResult::success("compare operation is not active");
	}
	if (_impl->status != VaultStepStatus::InProgress) {
		return VaultResult::success("compare operation is not active");
	}

	const uint32_t completed = _impl->currentIteration;
	const uint32_t total = _impl->totalIterationsSnapshot;
	clearSecrets(*_impl);
	_impl->completedIterations = completed;
	_impl->totalIterationsSnapshot = total;
	_impl->terminalMatch = false;
	_impl->status = VaultStepStatus::Cancelled;
	_impl->terminalCode = VaultCode::Ok;
	_impl->terminalMessage = "compare operation cancelled";
	return VaultResult::success("compare operation cancelled");
}

bool VaultCompareOperation::active() const {
	return _impl != nullptr && _impl->status == VaultStepStatus::InProgress;
}

VaultCompareOperationDiagnostics VaultCompareOperation::getDiagnostics() const {
	VaultCompareOperationDiagnostics diagnostics;
	if (!_impl) {
		return diagnostics;
	}

	diagnostics.storageAllocated = true;
	diagnostics.active = _impl->status == VaultStepStatus::InProgress;
	diagnostics.requestedPlacement = _impl->allocationPlacement;
	diagnostics.operationRegion = grasp::regionOf(_impl.get());
	diagnostics.hmacContextRegion = grasp::regionOf(_impl->hmac);
	return diagnostics;
}

VaultResult
Vault::beginCompare(VaultCompareOperation &operation, const char *password, const char *encodedHash) {
	if (!_impl) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (operation.active()) {
		return VaultResult::failure(
		    VaultCode::AlreadyInitialized,
		    "compare operation is already active"
		);
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}
	VaultResult result = ensureReady(_impl.get());
	if (!result) {
		return result;
	}

	result = ensureOperationStorage(operation._impl, _impl->config.memory.allocation);
	if (!result) {
		return result;
	}

	size_t passwordSize = 0;
	result = boundedCStringLength(password, _impl->config.maxPasswordLength, passwordSize);
	if (!result) {
		resetOperation(*operation._impl);
		return result;
	}
	result = prepareLocked(
	    *_impl,
	    *operation._impl,
	    reinterpret_cast<const uint8_t *>(password),
	    passwordSize,
	    encodedHash
	);
	if (!result) {
		resetOperation(*operation._impl);
		return result;
	}

	return initializeHmac(*operation._impl);
}

VaultResult Vault::beginCompare(
    VaultCompareOperation &operation,
    const uint8_t *password,
    size_t passwordLen,
    const char *encodedHash
) {
	if (!_impl) {
		return VaultResult::failure(VaultCode::AllocationFailed, "vault allocation failed");
	}
	if (operation.active()) {
		return VaultResult::failure(
		    VaultCode::AlreadyInitialized,
		    "compare operation is already active"
		);
	}

	VaultLock lock(_impl->mutex, _impl->config.useMutex);
	if (!lock) {
		return VaultResult::failure(VaultCode::InternalError, "failed to lock vault");
	}
	VaultResult result = ensureReady(_impl.get());
	if (!result) {
		return result;
	}

	result = ensureOperationStorage(operation._impl, _impl->config.memory.allocation);
	if (!result) {
		return result;
	}

	result = prepareLocked(*_impl, *operation._impl, password, passwordLen, encodedHash);
	if (!result) {
		resetOperation(*operation._impl);
		return result;
	}

	return initializeHmac(*operation._impl);
}

} // namespace vault

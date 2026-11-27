#pragma once

#include <Grasp.h>
#include <cstddef>
#include <cstdint>

#define VAULT_DEFAULT_COST 14
#define VAULT_MIN_COST 4
#define VAULT_MAX_COST 16
#define VAULT_MAX_PASSWORD_LENGTH 72
#define VAULT_RAW_SALT_LENGTH 16
#define VAULT_RAW_HASH_LENGTH 32
#define VAULT_MAX_SALT_LENGTH 96
#define VAULT_MAX_HASH_LENGTH 192

namespace vault {

struct VaultImpl;
struct VaultCompareOperationImpl;

/// Fill every output byte with cryptographically secure entropy. Return false
/// on any failure; callbacks must not throw. The caller owns context lifetime.
using VaultRandomFill = bool (*)(uint8_t *output, size_t outputSize, void *context) noexcept;

enum class VaultCode : uint8_t {
	Ok,
	NotInitialized,
	AlreadyInitialized,
	InvalidArgument,
	InvalidCost,
	InvalidSalt,
	InvalidHash,
	PasswordTooLong,
	EntropyFailed,
	HashFailed,
	AllocationFailed,
	BufferTooSmall,
	UnsupportedVersion,
	UnsupportedAlgorithm,
	CryptoError,
	InternalError,
};

struct VaultResult {
	VaultCode code = VaultCode::Ok;
	const char *message = "ok";

	explicit operator bool() const {
		return code == VaultCode::Ok;
	}

	static VaultResult success(const char *message = "ok") {
		VaultResult result;
		result.code = VaultCode::Ok;
		result.message = message;
		return result;
	}

	static VaultResult failure(VaultCode code, const char *message) {
		VaultResult result;
		result.code = code;
		result.message = message;
		return result;
	}
};

struct VaultConfig {
	uint8_t defaultCost = VAULT_DEFAULT_COST;
	uint8_t minCost = VAULT_MIN_COST;
	uint8_t maxCost = VAULT_MAX_COST;
	size_t maxPasswordLength = VAULT_MAX_PASSWORD_LENGTH;
	bool useMutex = true;
	/// Retained for source compatibility. Setting false is rejected by init().
	bool useConstantTimeCompare = true;
	/// Native hosts use their OS CSPRNG when null. ESP-IDF requires an explicit
	/// callback whose owner guarantees the hardware entropy prerequisites.
	VaultRandomFill randomFill = nullptr;
	void *randomContext = nullptr;
	grasp::MemoryPolicy memory{
	    .allocation = grasp::Placement::Internal,
	    .taskStack = grasp::Placement::Internal,
	};
};

struct VaultSaltResult : VaultResult {
	char value[VAULT_MAX_SALT_LENGTH + 1] = {};
};

struct VaultHashResult : VaultResult {
	char value[VAULT_MAX_HASH_LENGTH + 1] = {};
};

struct VaultCompareResult : VaultResult {
	bool match = false;
};

struct VaultRoundsResult : VaultResult {
	uint8_t value = 0;
};

struct VaultInfoResult : VaultResult {
	char algorithm[16] = {};
	char version[8] = {};
	uint8_t cost = 0;
};

enum class VaultStepStatus : uint8_t {
	Idle,
	InProgress,
	Complete,
	Cancelled,
	Failed,
};

struct VaultStepResult : VaultResult {
	VaultStepStatus status = VaultStepStatus::Idle;
	bool match = false;
	uint32_t iterationsCompleted = 0;
	uint32_t iterationsTotal = 0;

	bool inProgress() const {
		return code == VaultCode::Ok && status == VaultStepStatus::InProgress;
	}

	bool completed() const {
		return code == VaultCode::Ok && status == VaultStepStatus::Complete;
	}

	bool cancelled() const {
		return status == VaultStepStatus::Cancelled;
	}
};

struct VaultDiagnostics {
	bool initialized = false;
	bool mutexEnabled = false;
	grasp::Placement allocationPlacement = grasp::Placement::Default;
	grasp::Region implementationRegion = grasp::Region::Unknown;
	grasp::Region mutexControlRegion = grasp::Region::Unknown;
};

struct VaultCompareOperationDiagnostics {
	bool storageAllocated = false;
	bool active = false;
	grasp::Placement requestedPlacement = grasp::Placement::Default;
	grasp::Region operationRegion = grasp::Region::Unknown;
	grasp::Region hmacContextRegion = grasp::Region::Unknown;
};

class VaultCompareOperation {
  public:
	VaultCompareOperation();
	~VaultCompareOperation();

	VaultCompareOperation(const VaultCompareOperation &) = delete;
	VaultCompareOperation &operator=(const VaultCompareOperation &) = delete;
	VaultCompareOperation(VaultCompareOperation &&) = delete;
	VaultCompareOperation &operator=(VaultCompareOperation &&) = delete;

	/// Advance at most this many PBKDF2 iterations. Not a time budget; one owner
	/// must serialize step(), cancel(), restart and destruction.
	VaultStepResult step(uint32_t iterationBudget);
	/// Cancel between steps and wipe the password and derivation state.
	VaultResult cancel();
	bool active() const;
	VaultCompareOperationDiagnostics getDiagnostics() const;

  private:
	friend class Vault;
	grasp::UniquePtr<VaultCompareOperationImpl> _impl;
};

class Vault {
  public:
	Vault();
	~Vault();

	Vault(const Vault &) = delete;
	Vault &operator=(const Vault &) = delete;

	/// Lifecycle calls require external serialization with every user. Ordinary
	/// operations share an instance mutex by default. Never call from an ISR.
	VaultResult init(const VaultConfig &config = VaultConfig());
	VaultResult deinit();
	bool initialized() const;

	VaultSaltResult genSalt();
	VaultSaltResult genSalt(uint8_t cost);

	VaultHashResult hash(const char *password);
	VaultHashResult hash(const char *password, uint8_t cost);
	VaultHashResult hash(const char *password, const char *encodedSalt);
	VaultHashResult hash(const uint8_t *password, size_t passwordLen);
	VaultHashResult hash(const uint8_t *password, size_t passwordLen, uint8_t cost);
	VaultHashResult hash(const uint8_t *password, size_t passwordLen, const char *encodedSalt);

	/// Output capacities include the final NUL. A failure empties a valid,
	/// nonempty output buffer. hashTo inputs must not overlap output: such an
	/// invalid argument is rejected without changing either buffer.
	VaultResult genSaltTo(char *output, size_t outputSize);
	VaultResult genSaltTo(uint8_t cost, char *output, size_t outputSize);

	VaultResult hashTo(const char *password, char *output, size_t outputSize);
	VaultResult hashTo(const char *password, uint8_t cost, char *output, size_t outputSize);
	VaultResult
	hashTo(const char *password, const char *encodedSalt, char *output, size_t outputSize);
	VaultResult hashTo(const uint8_t *password, size_t passwordLen, char *output, size_t outputSize);
	VaultResult hashTo(
	    const uint8_t *password, size_t passwordLen, uint8_t cost, char *output, size_t outputSize
	);
	VaultResult hashTo(
	    const uint8_t *password,
	    size_t passwordLen,
	    const char *encodedSalt,
	    char *output,
	    size_t outputSize
	);

	/// Successful operation and matching password are separate: check both the
	/// result and result.match. Every comparison uses constant-time digest checks.
	VaultCompareResult compare(const char *password, const char *encodedHash);
	VaultCompareResult compare(const uint8_t *password, size_t passwordLen, const char *encodedHash);

	VaultResult
	beginCompare(VaultCompareOperation &operation, const char *password, const char *encodedHash);
	VaultResult beginCompare(
	    VaultCompareOperation &operation,
	    const uint8_t *password,
	    size_t passwordLen,
	    const char *encodedHash
	);

	VaultRoundsResult getRounds(const char *encodedHash);
	VaultRoundsResult getCost(const char *encodedHash);
	VaultInfoResult getInfo(const char *encodedHash);

	bool needsRehash(const char *encodedHash) const;
	bool needsRehash(const char *encodedHash, uint8_t targetCost) const;

	VaultDiagnostics getDiagnostics() const;

	const char *codeToString(VaultCode code) const;
	const char *cryptoBackendName() const;

  private:
	grasp::UniquePtr<VaultImpl> _impl;
};

} // namespace vault

#ifndef VAULT_DISABLE_GLOBAL_ALIASES
using Vault = vault::Vault;
using VaultCode = vault::VaultCode;
using VaultCompareOperation = vault::VaultCompareOperation;
using VaultCompareOperationDiagnostics = vault::VaultCompareOperationDiagnostics;
using VaultCompareResult = vault::VaultCompareResult;
using VaultConfig = vault::VaultConfig;
using VaultDiagnostics = vault::VaultDiagnostics;
using VaultHashResult = vault::VaultHashResult;
using VaultInfoResult = vault::VaultInfoResult;
using VaultResult = vault::VaultResult;
using VaultRandomFill = vault::VaultRandomFill;
using VaultRoundsResult = vault::VaultRoundsResult;
using VaultSaltResult = vault::VaultSaltResult;
using VaultStepResult = vault::VaultStepResult;
using VaultStepStatus = vault::VaultStepStatus;
#endif

#include <Vault.h>

#include <cstdio>

namespace {
int failures = 0;

void expect(bool value, const char *message) {
	if (!value) {
		std::printf("FAIL: %s\n", message);
		failures++;
	}
}

const char *knownHash =
    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c";

VaultConfig baseConfig() {
	VaultConfig config;
	config.defaultCost = 4;
	config.minCost = 4;
	config.maxCost = 6;
	return config;
}

VaultStepResult finish(VaultCompareOperation &operation) {
	VaultStepResult step = operation.step(64);
	while (step.inProgress()) {
		step = operation.step(64);
	}
	return step;
}
} // namespace

int main() {
	VaultCompareOperation operation;
	auto operationDiag = operation.getDiagnostics();
	expect(!operationDiag.storageAllocated, "operation storage is lazy");
	expect(!operationDiag.active, "fresh operation is inactive");
	VaultStepResult idle = operation.step(1);
	expect(
	    !idle && idle.code == VaultCode::NotInitialized,
	    "step before begin stays NotInitialized"
	);

	Vault first;
	VaultConfig internal = baseConfig();
	internal.memory.allocation = grasp::Placement::Internal;
	expect(static_cast<bool>(first.init(internal)), "internal policy init");

	VaultDiagnostics firstDiag = first.getDiagnostics();
	expect(firstDiag.initialized, "diagnostics report initialized");
	expect(firstDiag.mutexEnabled, "diagnostics report mutex enabled");
	expect(
	    firstDiag.allocationPlacement == grasp::Placement::Internal,
	    "diagnostics report allocation policy"
	);

	VaultResult begin = first.beginCompare(operation, "password", knownHash);
	expect(static_cast<bool>(begin), "begin compare under internal policy");
	operationDiag = operation.getDiagnostics();
	expect(operationDiag.storageAllocated, "operation storage allocated on begin");
	expect(operationDiag.active, "operation diagnostics report active");
	expect(
	    operationDiag.requestedPlacement == grasp::Placement::Internal,
	    "operation inherits internal placement"
	);

	expect(static_cast<bool>(first.deinit()), "deinit while operation active");
	VaultStepResult completed = finish(operation);
	expect(completed.completed() && completed.match, "active operation survives Vault deinit");

	Vault second;
	VaultConfig normal = baseConfig();
	normal.memory.allocation = grasp::Placement::Default;
	expect(static_cast<bool>(second.init(normal)), "default policy init");
	begin = second.beginCompare(operation, "password", knownHash);
	expect(static_cast<bool>(begin), "reused operation begins under new policy");
	operationDiag = operation.getDiagnostics();
	expect(
	    operationDiag.requestedPlacement == grasp::Placement::Default,
	    "operation is re-homed when policy changes"
	);
	expect(static_cast<bool>(operation.cancel()), "re-homed operation cancels");

	Vault requiredExternal;
	VaultConfig strict = baseConfig();
	strict.memory.allocation = grasp::Placement::RequireExternal;
	VaultResult strictResult = requiredExternal.init(strict);
	expect(
	    !strictResult && strictResult.code == VaultCode::AllocationFailed,
	    "unsupported required external policy fails deterministically"
	);

	Vault invalid;
	VaultConfig invalidConfig = baseConfig();
	invalidConfig.memory.allocation = static_cast<grasp::Placement>(0xff);
	VaultResult invalidResult = invalid.init(invalidConfig);
	expect(
	    !invalidResult && invalidResult.code == VaultCode::InvalidArgument,
	    "invalid memory policy is rejected"
	);

	Vault unusedTaskPolicy;
	VaultConfig taskPolicy = baseConfig();
	taskPolicy.memory.taskStack = grasp::Placement::RequireExternal;
	expect(
	    static_cast<bool>(unusedTaskPolicy.init(taskPolicy)),
	    "unused task stack policy does not impose an external-memory requirement"
	);

	if (failures != 0) {
		std::printf("%d memory tests failed\n", failures);
		return 1;
	}
	std::printf("memory tests passed\n");
	return 0;
}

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

const char *knownSalt = "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw";
const char *knownHash =
    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c";

VaultStepResult run(VaultCompareOperation &operation, uint32_t budget, int &steps) {
	VaultStepResult result = operation.step(budget);
	steps = 1;
	uint32_t previous = 0;
	while (result.inProgress()) {
		expect(result.iterationsCompleted > previous, "step makes progress");
		expect(result.iterationsCompleted - previous <= budget, "step respects budget");
		previous = result.iterationsCompleted;
		result = operation.step(budget);
		steps++;
	}
	return result;
}
} // namespace

int main() {
	Vault vault;
	VaultConfig config;
	config.defaultCost = 4;
	config.minCost = 4;
	config.maxCost = 6;
	expect(static_cast<bool>(vault.init(config)), "init");

	VaultCompareOperation operation;
	VaultResult begin = vault.beginCompare(operation, "password", knownHash);
	expect(static_cast<bool>(begin), "begin match");
	expect(operation.active(), "operation active after begin");

	VaultResult secondBegin = vault.beginCompare(operation, "password", knownHash);
	expect(
	    !secondBegin && secondBegin.code == VaultCode::AlreadyInitialized,
	    "active operation cannot restart"
	);

	int steps = 0;
	VaultStepResult result = run(operation, 17, steps);
	expect(result.completed() && result.match, "cooperative match");
	expect(
	    result.iterationsCompleted == 1000 && result.iterationsTotal == 1000,
	    "iteration totals"
	);
	expect(steps > 1, "cooperative compare uses multiple steps");
	expect(!operation.active(), "operation inactive after completion");

	begin = vault.beginCompare(operation, "wrong", knownHash);
	expect(static_cast<bool>(begin), "begin mismatch");
	result = run(operation, 31, steps);
	expect(result.completed() && !result.match, "cooperative mismatch");

	begin = vault.beginCompare(operation, "password", knownHash);
	expect(static_cast<bool>(begin), "begin cancellation");
	result = operation.step(9);
	expect(result.inProgress() && result.iterationsCompleted == 9, "partial step before cancel");
	expect(static_cast<bool>(operation.cancel()), "cancel succeeds");
	result = operation.step(9);
	expect(result.cancelled() && result.code == VaultCode::Ok, "cancelled terminal result");
	expect(!operation.active(), "operation inactive after cancel");

	begin = vault.beginCompare(operation, "password", knownHash);
	expect(static_cast<bool>(begin), "operation reusable after cancel");
	expect(static_cast<bool>(vault.deinit()), "deinit while operation active");
	result = run(operation, 23, steps);
	expect(result.completed() && result.match, "operation independent after begin");

	VaultCompareOperation invalid;
	VaultStepResult idle = invalid.step(1);
	expect(!idle && idle.code == VaultCode::NotInitialized, "step before begin");

	Vault vault2;
	expect(static_cast<bool>(vault2.init(config)), "second init");
	begin = vault2.beginCompare(invalid, "password", "bad-hash");
	expect(!begin && !invalid.active(), "invalid hash begin fails cleanly");

	uint8_t binaryPassword[] = {'p', 'a', 0x00, 's', 's'};
	VaultHashResult binaryHash = vault2.hash(binaryPassword, sizeof(binaryPassword), knownSalt);
	expect(static_cast<bool>(binaryHash), "binary password hash");
	VaultCompareOperation binaryOperation;
	begin = vault2.beginCompare(
	    binaryOperation,
	    binaryPassword,
	    sizeof(binaryPassword),
	    binaryHash.value
	);
	expect(static_cast<bool>(begin), "binary begin");
	result = run(binaryOperation, 19, steps);
	expect(result.completed() && result.match, "binary cooperative match");
	begin = vault2.beginCompare(binaryOperation, "pa", binaryHash.value);
	expect(static_cast<bool>(begin), "truncated binary begin");
	result = run(binaryOperation, 19, steps);
	expect(result.completed() && !result.match, "binary differs from truncated string");

	VaultCompareOperation zeroBudget;
	begin = vault2.beginCompare(zeroBudget, "password", knownHash);
	expect(static_cast<bool>(begin), "begin zero budget");
	result = zeroBudget.step(0);
	expect(
	    !result && result.status == VaultStepStatus::Failed && !zeroBudget.active(),
	    "zero budget is terminal error"
	);

	VaultCompareResult synchronous = vault2.compare("password", knownHash);
	expect(synchronous && synchronous.match, "synchronous compare preserved");

	if (failures != 0) {
		std::printf("%d cooperative tests failed\n", failures);
		return 1;
	}
	std::printf("cooperative tests passed\n");
	return 0;
}

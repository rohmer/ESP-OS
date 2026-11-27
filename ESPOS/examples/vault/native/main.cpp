#include <Vault.h>
#include <cstdio>
#include <cstring>

int main(int argc, char** argv)
{
    const bool quick_test = argc == 2 && std::strcmp(argv[1], "--quick-test") == 0;
    if (argc > 1 && !quick_test) {
        std::fputs("Usage: vault_example [--quick-test]\n", stderr);
        return 2;
    }
    Vault hasher;
    const auto initialized = hasher.init();
    if (!initialized) {
        std::fprintf(stderr, "Vault init: %s\n", initialized.message);
        return 1;
    }
    const auto cost = static_cast<std::uint8_t>(quick_test ? 4 : VAULT_DEFAULT_COST);
    if (quick_test) std::puts("TEST MODE: reduced cost 4; do not use for stored production passwords");
    // This literal is demonstration data. Real applications own and clear input.
    constexpr char password[] = "a demonstration password";
    const auto record = hasher.hash(password, cost);
    if (!record) {
        std::fprintf(stderr, "Vault hash: %s\n", record.message);
        return 1;
    }
    const auto correct = hasher.compare(password, record.value);
    const auto wrong = hasher.compare("a different password", record.value);
    if (!correct || !correct.match || !wrong || wrong.match) return 1;

    VaultCompareOperation operation;
    const auto begun = hasher.beginCompare(operation, password, record.value);
    if (!begun) return 1;
    auto step = operation.step(256);
    while (step.inProgress()) {
        // A GUI/RTOS application can return control to its event loop here.
        step = operation.step(256);
    }
    if (!step.completed() || !step.match) return 1;
    const auto info = hasher.getInfo(record.value);
    if (!info || info.cost != cost) return 1;
    std::printf("Verified %s %s, cost %u.\n", info.algorithm, info.version,
        static_cast<unsigned>(info.cost));
    std::puts("VAULT_EXAMPLE_OK");
}

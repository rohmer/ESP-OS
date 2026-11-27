#define VAULT_DISABLE_GLOBAL_ALIASES
#include <vault/Vault.h>
#include <type_traits>
static_assert(!std::is_copy_constructible_v<vault::Vault>);
int main() {
    vault::Vault instance;
    vault::VaultConfig config;config.defaultCost=4;
    return instance.init(config) ? 0 : 1;
}

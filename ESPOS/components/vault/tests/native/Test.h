#pragma once
#include <Vault.h>
#include <internal/VaultCrypto.h>
#include <internal/VaultFormat.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace test {
inline std::size_t checks = 0;
inline void require(bool condition, const char* expression, const char* file, int line) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "VAULT_TEST_FAILED %s:%d: %s\n", file, line, expression);
        std::exit(1);
    }
}
inline VaultConfig config() {
    VaultConfig result;
    result.defaultCost = 4;
    return result;
}
inline constexpr const char* salt = "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw";
inline constexpr const char* hash = "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c";
inline bool deterministicRandom(std::uint8_t* output, std::size_t size, void* context) noexcept {
    const auto offset = context ? *static_cast<unsigned*>(context) : 0;
    for (std::size_t i=0;i<size;++i) output[i]=static_cast<std::uint8_t>(i+offset);
    return true;
}
inline bool rejectRandom(std::uint8_t*, std::size_t, void*) noexcept { return false; }
inline int done(const char* area) {
    std::printf("VAULT_TEST_OK %s checks=%zu\n", area, checks);
    return 0;
}
}
#define CHECK(value) test::require(static_cast<bool>(value), #value, __FILE__, __LINE__)

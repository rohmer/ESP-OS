#pragma once
// Reuse Grasp's allocation model and add an observation point before release.
// This is a test backend; it is never compiled into Vault's production target.
#define heap_caps_free vault_test_heap_release
#include "../../../grasp/tests/native/fakes/esp_heap_caps.h"
#undef heap_caps_free

inline const unsigned char* vault_test_secret = nullptr;
inline std::size_t vault_test_secret_size = 0;
inline bool vault_test_secret_released_unwiped = false;
inline bool vault_test_block_contains_secret(const void* pointer, std::size_t size) {
    if (!pointer || !vault_test_secret || !vault_test_secret_size || size < vault_test_secret_size) return false;
    const auto* bytes=static_cast<const unsigned char*>(pointer);
    for (std::size_t i=0;i<=size-vault_test_secret_size;++i) {
        if (std::memcmp(bytes+i,vault_test_secret,vault_test_secret_size)==0) return true;
    }
    return false;
}
inline bool vault_test_live_contains_secret() {
    for (const auto& allocation:fake_heap_caps_sizes) {
        if (vault_test_block_contains_secret(allocation.first,allocation.second)) return true;
    }
    return false;
}
inline void heap_caps_free(void* pointer) {
    const auto found=fake_heap_caps_sizes.find(pointer);
    if (found!=fake_heap_caps_sizes.end() && vault_test_block_contains_secret(pointer,found->second)) {
        vault_test_secret_released_unwiped=true;
    }
    vault_test_heap_release(pointer);
}

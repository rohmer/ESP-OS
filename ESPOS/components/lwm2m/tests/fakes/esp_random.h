#pragma once
#include <cstdint>
inline std::uint32_t esp_random() noexcept {
    static std::uint32_t state=0x71ac23f4u;
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
}

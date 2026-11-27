// Generated from tools/python/fat_storage_targets.json; do not edit.
// Regenerate: python tools/python/generate_fat_storage_targets.py
// Source SHA-256: 80e1e76858b3060c4a747795b5654b8d867e38d3776d87a38660f4119d59c417
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace espos::creator::fat_targets {

struct Pins { int clk, cmd, d0, d1, d2, d3; };

struct Target {
    const char* id;
    int gpio_count;
    std::uint64_t valid_mask;
    std::uint64_t output_mask;
    // SDK default quad-flash routes, not a universal board reservation list.
    std::uint64_t reserved_mask;
    // Advisory: optional default PSRAM CS1 / octal-memory routes.
    std::uint64_t optional_memory_mask;
    bool sdmmc;
    int sdmmc_default_slot;
    bool sdmmc_gpio_matrix;
    bool spi3;
    // Fixed IOMUX routes only; GPIO-matrix slots can be freely configured.
    std::array<Pins, 2> sdmmc_slots;
};

inline constexpr std::array<Target, 13> targets = {{
    Target{"esp32s3", 49, 0x0001FFFFFC3FFFFFULL, 0x0001FFFFFC3FFFFFULL, 0x00000001F8000000ULL, 0x0000003E04000000ULL, true, 1, true, true, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32", 40, 0x000000FF0EFFFFFFULL, 0x000000030EFFFFFFULL, 0x0000000000000FC0ULL, 0x0000000000000000ULL, true, 1, false, true, {{Pins{6, 11, 7, 8, 9, 10}, Pins{14, 15, 2, 4, 12, 13}}}},
    Target{"esp32s2", 47, 0x00007FFFFC3FFFFFULL, 0x00003FFFFC3FFFFFULL, 0x00000001F8000000ULL, 0x0000003E04000000ULL, false, -1, false, true, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32c2", 21, 0x00000000001FFFFFULL, 0x00000000001FFFFFULL, 0x000000000003F000ULL, 0x0000000000000000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32c3", 22, 0x00000000003FFFFFULL, 0x00000000003FFFFFULL, 0x000000000003F000ULL, 0x0000000000000000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32c5", 29, 0x000000001FFFFFFFULL, 0x000000001FFFFFFFULL, 0x0000000000770000ULL, 0x0000000000008000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32c6", 31, 0x000000007FFFFFFFULL, 0x000000007FFFFFFFULL, 0x0000000077000000ULL, 0x0000000000000000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32c61", 30, 0x000000003FFFFFFFULL, 0x000000003FFFFFFFULL, 0x00000000003B8000ULL, 0x0000000000004000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32h2", 28, 0x000000000FFFFFFFULL, 0x000000000FFFFFFFULL, 0x00000000001F8000ULL, 0x0000000000000000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32p4", 55, 0x007FFFFFFFFFFFFFULL, 0x007FFFFFFFFFFFFFULL, 0x0000000000000000ULL, 0x0000000000000000ULL, true, 1, true, true, {{Pins{43, 44, 39, 40, 41, 42}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32h21", 26, 0x0000000003FFFFFFULL, 0x0000000003FFFFFFULL, 0x0000000003F00000ULL, 0x0000000000000000ULL, false, -1, false, false, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32h4", 40, 0x000000FFFFFFFFFFULL, 0x000000FFFFFFFFFFULL, 0x0000000000001F80ULL, 0x0000000000000040ULL, false, -1, false, true, {{Pins{-1, -1, -1, -1, -1, -1}, Pins{-1, -1, -1, -1, -1, -1}}}},
    Target{"esp32s31", 62, 0x3FFFFDFFDFFFFFFFULL, 0x3FFFFDFFDFFFFFFFULL, 0x00000001DC000000ULL, 0x0000000000000000ULL, true, 0, false, true, {{Pins{24, 25, 20, 21, 22, 23}, Pins{39, 40, 35, 36, 37, 38}}}},
}};

inline constexpr const Target* find(std::string_view id) {
    for (const auto& target : targets) {
        if (id == target.id) return &target;
    }
    return nullptr;
}

} // namespace espos::creator::fat_targets

#pragma once

#include <cstdint>

namespace grasp {

enum class Capability : std::uint8_t {
    None = 0,
    /// DMA-capable storage as defined by the target heap/peripheral contract.
    /// Peripheral-specific cache synchronization/alignment can still be needed.
    Dma = 1U << 0,
    /// Executable heap storage, if the target exposes one. This can be 32-bit
    /// access-only memory: do not assume arbitrary byte access or use it as
    /// ordinary C++ object storage. Memory-protected targets may reject it.
    Executable = 1U << 1,
};

[[nodiscard]] constexpr Capability operator|(Capability lhs, Capability rhs) noexcept {
    return static_cast<Capability>(
        static_cast<std::uint8_t>(lhs) | static_cast<std::uint8_t>(rhs));
}

[[nodiscard]] constexpr Capability operator&(Capability lhs, Capability rhs) noexcept {
    return static_cast<Capability>(
        static_cast<std::uint8_t>(lhs) & static_cast<std::uint8_t>(rhs));
}

constexpr Capability &operator|=(Capability &lhs, Capability rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

[[nodiscard]] constexpr bool hasCapability(Capability set, Capability capability) noexcept {
    return (set & capability) == capability;
}

inline constexpr std::uint8_t KnownCapabilityBits =
    static_cast<std::uint8_t>(Capability::Dma) |
    static_cast<std::uint8_t>(Capability::Executable);

[[nodiscard]] constexpr bool validCapabilities(Capability capabilities) noexcept {
    return (static_cast<std::uint8_t>(capabilities) & ~KnownCapabilityBits) == 0;
}

} // namespace grasp

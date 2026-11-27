#pragma once

#include <cstdint>

namespace grasp {

enum class Placement : std::uint8_t {
    /// Use the backend's default heap; this does not inherit another policy.
    Default,
    /// Require internal memory (ordinary process heap on a generic host).
    Internal,
    /// Prefer PSRAM, then retry internal memory with every other requirement.
    PreferExternal,
    /// Require external memory; fail if the requested heap is unavailable.
    RequireExternal,
};

enum class Region : std::uint8_t {
    Unknown,
    Internal,
    External,
};

[[nodiscard]] constexpr bool validPlacement(Placement placement) noexcept {
    switch (placement) {
        case Placement::Default:
        case Placement::Internal:
        case Placement::PreferExternal:
        case Placement::RequireExternal:
            return true;
    }

    return false;
}

[[nodiscard]] constexpr const char *toString(Placement placement) noexcept {
    switch (placement) {
        case Placement::Default:
            return "default";
        case Placement::Internal:
            return "internal";
        case Placement::PreferExternal:
            return "prefer-external";
        case Placement::RequireExternal:
            return "require-external";
    }

    return "unknown";
}

[[nodiscard]] constexpr const char *toString(Region region) noexcept {
    switch (region) {
        case Region::Unknown:
            return "unknown";
        case Region::Internal:
            return "internal";
        case Region::External:
            return "external";
    }

    return "unknown";
}

} // namespace grasp

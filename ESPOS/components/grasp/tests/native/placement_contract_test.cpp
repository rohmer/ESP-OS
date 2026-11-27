#include <Grasp.h>
#include <grasp/internal/Platform.h>

#include <cassert>
#include <cstring>
#include <type_traits>

int main() {
    static_assert(std::is_enum_v<grasp::Placement>);
    static_assert(std::is_enum_v<grasp::Region>);

    static_assert(grasp::Placement::Default != grasp::Placement::Internal);
    static_assert(grasp::Placement::PreferExternal != grasp::Placement::RequireExternal);
    static_assert(grasp::Region::Unknown != grasp::Region::Internal);
    static_assert(grasp::Region::Internal != grasp::Region::External);

    assert(std::strcmp(grasp::toString(grasp::Placement::Default), "default") == 0);
    assert(std::strcmp(grasp::toString(grasp::Placement::Internal), "internal") == 0);
    assert(std::strcmp(grasp::toString(grasp::Placement::PreferExternal), "prefer-external") == 0);
    assert(std::strcmp(grasp::toString(grasp::Placement::RequireExternal), "require-external") == 0);

    assert(std::strcmp(grasp::toString(grasp::Region::Unknown), "unknown") == 0);
    assert(std::strcmp(grasp::toString(grasp::Region::Internal), "internal") == 0);
    assert(std::strcmp(grasp::toString(grasp::Region::External), "external") == 0);

#if defined(ESP32)
    assert(grasp::Internal::platformKind() == grasp::Internal::PlatformKind::Esp32);
    assert(std::strcmp(grasp::Internal::platformName(), "esp32") == 0);
#else
    assert(grasp::Internal::platformKind() == grasp::Internal::PlatformKind::Generic);
    assert(std::strcmp(grasp::Internal::platformName(), "generic") == 0);
#endif

    return 0;
}

#include <Grasp.h>
#include <esp_heap_caps.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

void assertInternalCaps(std::uint32_t caps) {
    assert((caps & MALLOC_CAP_INTERNAL) != 0);
    assert((caps & MALLOC_CAP_8BIT) != 0);
    assert((caps & MALLOC_CAP_SPIRAM) == 0);
}

void assertExternalCaps(std::uint32_t caps) {
    assert((caps & MALLOC_CAP_SPIRAM) != 0);
    assert((caps & MALLOC_CAP_8BIT) != 0);
}

} // namespace

int main() {
    fake_heap_caps_reset();
    auto *internal = grasp::allocate(32, grasp::Placement::Internal);
    assert(internal != nullptr);
    assertInternalCaps(fake_heap_caps_last_caps);
    grasp::free(internal);

    fake_heap_caps_reset();
    auto *external = grasp::allocate(32, grasp::Placement::RequireExternal);
    assert(external != nullptr);
    assertExternalCaps(fake_heap_caps_last_caps);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 0);
    grasp::free(external);

    fake_heap_caps_reset();
    fake_heap_caps_fail_external = true;
    auto *fallback = grasp::allocate(32, grasp::Placement::PreferExternal);
    assert(fallback != nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 1);
    assertInternalCaps(fake_heap_caps_last_caps);
    grasp::free(fallback);

    fake_heap_caps_reset();
    fake_heap_caps_fail_external = true;
    assert(grasp::allocate(32, grasp::Placement::RequireExternal) == nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 0);

    fake_heap_caps_reset();
    auto *aligned = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 33,
        .placement = grasp::Placement::RequireExternal,
        .alignment = 64,
    });
    assert(aligned != nullptr);
    assert(fake_heap_caps_aligned_attempts == 1);
    assertExternalCaps(fake_heap_caps_last_caps);
    assert(reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0);
    grasp::free(aligned);

    fake_heap_caps_reset();
    fake_heap_caps_fail_external = true;
    auto *zeroed = static_cast<unsigned char *>(
        grasp::calloc(8, sizeof(unsigned char), grasp::Placement::PreferExternal));
    assert(zeroed != nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 1);
    for (std::size_t i = 0; i < 8; ++i) {
        assert(zeroed[i] == 0);
    }
    grasp::free(zeroed);

    fake_heap_caps_reset();
    auto *buffer = static_cast<unsigned char *>(grasp::allocate(8, grasp::Placement::Internal));
    assert(buffer != nullptr);
    std::memset(buffer, 0x3C, 8);

    fake_heap_caps_reset();
    fake_heap_caps_fail_external = true;
    auto *migrated = static_cast<unsigned char *>(
        grasp::reallocate(buffer, 32, grasp::Placement::PreferExternal));
    assert(migrated != nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 1);
    assertInternalCaps(fake_heap_caps_last_caps);
    for (std::size_t i = 0; i < 8; ++i) {
        assert(migrated[i] == 0x3C);
    }
    grasp::free(migrated);

    fake_heap_caps_reset();
    auto *preserved = static_cast<unsigned char *>(grasp::allocate(8, grasp::Placement::Internal));
    assert(preserved != nullptr);
    std::memset(preserved, 0x7E, 8);

    fake_heap_caps_reset();
    fake_heap_caps_fail_external = true;
    assert(grasp::reallocate(preserved, 32, grasp::Placement::RequireExternal) == nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 0);
    for (std::size_t i = 0; i < 8; ++i) {
        assert(preserved[i] == 0x7E);
    }
    grasp::free(preserved);

    return 0;
}

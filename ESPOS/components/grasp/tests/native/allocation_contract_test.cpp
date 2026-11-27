#include <Grasp.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

int main() {
    static_assert(grasp::DefaultAlignment == alignof(std::max_align_t));

    assert(grasp::allocate(0) == nullptr);
    assert(grasp::calloc(0, 16) == nullptr);
    assert(grasp::calloc(16, 0) == nullptr);
    assert(grasp::calloc(std::numeric_limits<std::size_t>::max(), 2) == nullptr);

    assert(grasp::allocate(grasp::AllocationRequest{
               .sizeBytes = 64,
               .placement = grasp::Placement::Default,
               .alignment = 0,
           }) == nullptr);
    assert(grasp::allocate(grasp::AllocationRequest{
               .sizeBytes = 64,
               .placement = grasp::Placement::Default,
               .alignment = 3,
           }) == nullptr);

    const auto invalidPlacement = static_cast<grasp::Placement>(0xFF);
    assert(!grasp::validPlacement(invalidPlacement));
    assert(grasp::allocate(64, invalidPlacement) == nullptr);
    assert(grasp::calloc(4, 16, invalidPlacement) == nullptr);
    assert(!grasp::supports(invalidPlacement));

    auto *aligned = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 65,
        .placement = grasp::Placement::Internal,
        .alignment = 64,
    });
    assert(aligned != nullptr);
    assert(reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0);
    grasp::free(aligned);

    auto *zeroed = static_cast<unsigned char *>(grasp::calloc(32, sizeof(unsigned char)));
    assert(zeroed != nullptr);
    for (std::size_t i = 0; i < 32; ++i) {
        assert(zeroed[i] == 0);
    }
    grasp::free(zeroed);

    auto *buffer = static_cast<unsigned char *>(grasp::allocate(16));
    assert(buffer != nullptr);
    for (std::size_t i = 0; i < 16; ++i) {
        buffer[i] = static_cast<unsigned char>(i + 1);
    }

    auto *resized = static_cast<unsigned char *>(grasp::reallocate(buffer, 64));
    assert(resized != nullptr);
    for (std::size_t i = 0; i < 16; ++i) {
        assert(resized[i] == static_cast<unsigned char>(i + 1));
    }

    assert(grasp::reallocate(resized, 0) == nullptr);

    auto *preferred = grasp::allocate(32, grasp::Placement::PreferExternal);
    assert(preferred != nullptr);
    grasp::free(preferred);

    assert(grasp::allocate(32, grasp::Placement::RequireExternal) == nullptr);
    assert(grasp::calloc(2, 16, grasp::Placement::RequireExternal) == nullptr);

    auto *preserved = static_cast<unsigned char *>(grasp::allocate(8));
    assert(preserved != nullptr);
    std::memset(preserved, 0x5A, 8);
    assert(grasp::reallocate(preserved, 32, grasp::Placement::RequireExternal) == nullptr);
    for (std::size_t i = 0; i < 8; ++i) {
        assert(preserved[i] == 0x5A);
    }
    grasp::free(preserved);

    auto *invalidPreserved = static_cast<unsigned char *>(grasp::allocate(8));
    assert(invalidPreserved != nullptr);
    std::memset(invalidPreserved, 0xA5, 8);
    assert(grasp::reallocate(invalidPreserved, 32, invalidPlacement) == nullptr);
    for (std::size_t i = 0; i < 8; ++i) {
        assert(invalidPreserved[i] == 0xA5);
    }
    grasp::free(invalidPreserved);

    grasp::free(nullptr);
    return 0;
}

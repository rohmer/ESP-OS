#include <Grasp.h>
#include <esp_heap_caps.h>

#include <cassert>
#include <cstdint>

int main() {
    fake_heap_caps_reset();

    grasp::Buffer preferred(32, grasp::Placement::PreferExternal);
    assert(preferred.data() != nullptr);
    assert(preferred.region() == grasp::Region::External);
    auto *bytes = preferred.data<std::uint8_t>();
    bytes[0] = 0xA5;
    bytes[1] = 0x5A;

    fake_heap_caps_fail_external = true;
    assert(preferred.resize(64));
    assert(preferred.size() == 64);
    assert(preferred.placement() == grasp::Placement::PreferExternal);
    assert(preferred.region() == grasp::Region::Internal);
    assert(preferred.data<std::uint8_t>()[0] == 0xA5);
    assert(preferred.data<std::uint8_t>()[1] == 0x5A);

    fake_heap_caps_reset();
    grasp::Buffer required(32, grasp::Placement::RequireExternal);
    assert(required.data() != nullptr);
    assert(required.region() == grasp::Region::External);
    void *original = required.data();
    required.data<std::uint8_t>()[0] = 0x77;

    fake_heap_caps_fail_external = true;
    assert(!required.resize(128));
    assert(required.data() == original);
    assert(required.size() == 32);
    assert(required.placement() == grasp::Placement::RequireExternal);
    assert(required.region() == grasp::Region::External);
    assert(required.data<std::uint8_t>()[0] == 0x77);

    required.reset();
    preferred.reset();
    assert(fake_heap_caps_allocations.empty());
    return 0;
}

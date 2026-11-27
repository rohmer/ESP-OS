#include <Grasp.h>
#include <grasp/pmr/MemoryResource.h>
#include <grasp/json/Json.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory_resource>
#include <vector>

namespace {
struct Reading {
    explicit Reading(float input) noexcept : value(input) {}
    float value;
};

bool run_example()
{
    grasp::Buffer buffer(128, grasp::Placement::PreferExternal);
    if (!buffer.data()) return false;
    std::memcpy(buffer.data(), "grasp", 6);
    if (!buffer.resize(256) || buffer.size() != 256) return false;
    if (std::memcmp(buffer.data(), "grasp", 6) != 0) return false;

    auto reading = grasp::makeUnique<Reading>(grasp::Placement::Internal, 21.5f);
    if (!reading || reading->value != 21.5f) return false;

    auto samples = grasp::makeVector<float>(grasp::Placement::PreferExternal);
    samples.reserve(4);
    samples.push_back(reading->value);
    if (samples[0] != 21.5f) return false;

    auto title = grasp::makeString(grasp::Placement::Internal);
    title = "grasp example";
    if (title != "grasp example") return false;

    // The resource must outlive every PMR container that uses it.
    grasp::MemoryResource resource(grasp::Placement::Internal);
    std::pmr::vector<unsigned> channels(&resource);
    channels.push_back(3);
    if (channels[0] != 3) return false;

    auto* aligned = grasp::allocate({
        .sizeBytes = 128, .placement = grasp::Placement::Internal, .alignment = 64});
    if (!aligned) return false;
    const bool correctly_aligned = reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0;
    grasp::free(aligned);
    if (!correctly_aligned) return false;

    // Placement is fixed in the JSON type and applies to every nested value.
    using Json = grasp::json::Document<grasp::Placement::PreferExternal>;
    auto settings = Json::parse(R"({"name":"grasp example","samples":[21.5,22.0]})", nullptr, false);
    if (settings.is_discarded()) return false;
    settings["enabled"] = true;
    auto serialized = settings.dump();
    if (Json::parse(serialized, nullptr, false) != settings) return false;

    // The host backend never silently pretends that PSRAM or DMA exists.
    auto* external = grasp::allocate(16, grasp::Placement::RequireExternal);
    auto* dma = grasp::allocate({.sizeBytes = 16, .capabilities = grasp::Capability::Dma});
    const bool unavailable = external == nullptr && dma == nullptr;
    grasp::free(external);
    grasp::free(dma);
    return unavailable;
}
} // namespace

int main()
{
    if (!run_example()) {
        std::fputs("Grasp example failed\n", stderr);
        return 1;
    }
    std::puts("GRASP_EXAMPLE_OK");
}

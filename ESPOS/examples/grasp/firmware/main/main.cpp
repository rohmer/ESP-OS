#include <Grasp.h>
#include <grasp/freertos/Mutex.h>
#include <grasp/freertos/Queue.h>
#include "esp_log.h"

#include <cstdint>

namespace {
struct Reading { unsigned channel; float value; };

bool demonstrate()
{
    grasp::Buffer bulk(8192, grasp::Placement::PreferExternal);
    if (!bulk.data()) return false;
    ESP_LOGI("grasp_example", "Bulk buffer: %u bytes in %s",
        static_cast<unsigned>(bulk.size()), grasp::toString(bulk.region()));

    auto reading = grasp::makeUnique<Reading>(grasp::Placement::Internal, 3u, 21.5f);
    if (!reading) return false;
    auto queue = grasp::FreeRTOS::Queue<Reading>::create({
        .length = 8,
        .storagePlacement = grasp::Placement::Internal,
        .usage = grasp::FreeRTOS::QueueUsage::IsrAccessible,
    });
    auto mutex = grasp::FreeRTOS::Mutex::create();
    if (!queue || !mutex) return false;

    Reading received{};
    if (!queue.send(*reading) || !queue.receive(received) || received.channel != 3) return false;
    if (!mutex.lock()) return false;
    bulk.data<std::uint8_t>()[0] = 42;
    mutex.unlock();

    void* dma = grasp::allocate({
        .sizeBytes = 1024,
        .placement = grasp::Placement::Internal,
        .alignment = 64,
        .capabilities = grasp::Capability::Dma,
    });
    if (!dma) return false;
    const bool aligned = reinterpret_cast<std::uintptr_t>(dma) % 64 == 0;
    grasp::free(dma);
    const auto stats = grasp::memoryStats(grasp::Region::Internal);
    if (stats.freeBytes) ESP_LOGI("grasp_example", "Internal free: %u bytes",
        static_cast<unsigned>(*stats.freeBytes));
    return aligned;
}
} // namespace

extern "C" void app_main()
{
    if (demonstrate()) ESP_LOGI("grasp_example", "GRASP_FIRMWARE_EXAMPLE_OK");
    else ESP_LOGE("grasp_example", "Grasp example failed: insufficient compatible memory or API failure");
}

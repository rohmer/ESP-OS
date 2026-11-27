#include <Grasp.h>
#include <grasp/pmr/MemoryResource.h>
#include <grasp/json/Json.h>
#include <grasp/freertos/BinarySemaphore.h>
#include <grasp/freertos/CountingSemaphore.h>
#include <grasp/freertos/Mutex.h>
#include <grasp/freertos/Queue.h>
#include <grasp/freertos/Task.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory_resource>
#include <utility>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool ok, const char* expression, unsigned line)
{
    ++checks;
    if (!ok) {
        ESP_LOGE("grasp_qa", "GRASP_FIRMWARE_FAILED line=%u expression=%s", line, expression);
        std::abort();
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

struct alignas(64) Aligned { std::uint32_t value; explicit Aligned(unsigned v) noexcept : value(v) {} };

void memory_contracts()
{
    using grasp::Placement;
    auto* bytes = static_cast<std::uint8_t*>(grasp::allocate(57, Placement::Internal));
    CHECK(bytes);
    CHECK(reinterpret_cast<std::uintptr_t>(bytes) % alignof(std::max_align_t) == 0);
    CHECK(grasp::regionOf(bytes) == grasp::Region::Internal);
    for (unsigned i = 0; i != 57; ++i) bytes[i] = static_cast<std::uint8_t>(i);
    auto* grown = static_cast<std::uint8_t*>(grasp::reallocate(bytes, 257, Placement::Internal));
    CHECK(grown);
    CHECK(reinterpret_cast<std::uintptr_t>(grown) % alignof(std::max_align_t) == 0);
    for (unsigned i = 0; i != 57; ++i) CHECK(grown[i] == i);
    auto* preserved = grasp::reallocate(grown, std::numeric_limits<std::size_t>::max(), Placement::Internal);
    CHECK(preserved == nullptr);
    CHECK(grown[56] == 56);
    grasp::free(grown);
    auto* zeroed = static_cast<std::uint8_t*>(grasp::calloc(31, 3, Placement::Internal));
    CHECK(zeroed);
    CHECK(reinterpret_cast<std::uintptr_t>(zeroed) % alignof(std::max_align_t) == 0);
    for (unsigned i = 0; i != 93; ++i) CHECK(zeroed[i] == 0);
    grasp::free(zeroed);
    CHECK(grasp::calloc(std::numeric_limits<std::size_t>::max(), 2) == nullptr);
    CHECK(grasp::allocate({.sizeBytes=32, .placement=Placement::Internal, .alignment=3}) == nullptr);
    CHECK(grasp::allocate({.sizeBytes=32, .capabilities=static_cast<grasp::Capability>(0x80)}) == nullptr);
    auto* dma = grasp::allocate({.sizeBytes=1024, .placement=Placement::Internal,
        .alignment=64, .capabilities=grasp::Capability::Dma});
    CHECK(dma);
    CHECK(reinterpret_cast<std::uintptr_t>(dma) % 64 == 0);
    CHECK(esp_ptr_dma_capable(dma));
    CHECK(esp_ptr_internal(dma));
    grasp::free(dma);
    auto aligned = grasp::makeUnique<Aligned>(Placement::Internal, 42u);
    CHECK(aligned && aligned->value == 42);
    CHECK(reinterpret_cast<std::uintptr_t>(aligned.get()) % 64 == 0);
    const bool external = grasp::supports(Placement::RequireExternal);
    grasp::Buffer bulk(32768, Placement::PreferExternal);
    CHECK(bulk.data());
    CHECK(bulk.region() == (external ? grasp::Region::External : grasp::Region::Internal));
    bulk.data<std::uint8_t>()[0] = 0xa5;
    CHECK(bulk.resize(65536));
    CHECK(bulk.data<std::uint8_t>()[0] == 0xa5);
    const auto* old = bulk.data();
    CHECK(!bulk.resize(std::numeric_limits<std::size_t>::max()));
    CHECK(bulk.data() == old && bulk.size() == 65536);
    grasp::Buffer moved(std::move(bulk));
    CHECK(!bulk.data() && moved.data() == old);
    grasp::free(moved.release());
    CHECK(moved.empty());
    grasp::Buffer strict(1024, Placement::RequireExternal);
    CHECK(external ? strict.region() == grasp::Region::External : strict.data() == nullptr);
    ESP_LOGI("grasp_qa", "GRASP_MEMORY_OK external=%d max_align=%u", external,
        static_cast<unsigned>(alignof(std::max_align_t)));
}

void container_contracts()
{
    auto values = grasp::makeVector<unsigned>(grasp::Placement::Internal);
    for (unsigned i = 0; i != 256; ++i) values.push_back(i * i);
    CHECK(values[255] == 65025);
    CHECK(grasp::regionOf(values.data()) == grasp::Region::Internal);
    grasp::MemoryResource resource(grasp::Placement::Internal);
    std::pmr::vector<Aligned> aligned(&resource);
    aligned.emplace_back(73);
    CHECK(aligned.front().value == 73);
    CHECK(reinterpret_cast<std::uintptr_t>(aligned.data()) % 64 == 0);
    for (unsigned n = 0; n != 500; ++n) {
        grasp::Buffer storage(32 + n % 127, grasp::Placement::Internal);
        CHECK(storage.data());
        storage.data<std::uint8_t>()[0] = 42;
        CHECK(storage.resize(256 + n % 127));
        CHECK(storage.data<std::uint8_t>()[0] == 42);
    }
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("grasp_qa", "GRASP_CONTAINERS_OK iterations=500");
}

template<grasp::Placement P>
void json_policy_contracts(grasp::Region expected)
{
    using Json = grasp::json::Document<P>;
    auto document = Json::parse(R"({"device":"ESP-OS","values":[1,2,3],"unicode":"caf\u00e9 \u03c2"})", nullptr, false);
    CHECK(!document.is_discarded());
    const auto& object = document.template get_ref<const typename Json::object_t&>();
    CHECK(grasp::regionOf(&object) == expected);
    document["long_payload"] = grasp::json::String<P>(256, 'x');
    const auto& text = document["long_payload"].template get_ref<const typename Json::string_t&>();
    CHECK(grasp::regionOf(&text) == expected && grasp::regionOf(text.data()) == expected);
    const auto& array = document["values"].template get_ref<const typename Json::array_t&>();
    CHECK(grasp::regionOf(&array) == expected && grasp::regionOf(array.data()) == expected);
    auto output = document.dump();
    CHECK(output.size() > 256 && grasp::regionOf(output.data()) == expected);
    CHECK(Json::parse(output, nullptr, false) == document);
    auto copy = document;
    CHECK(copy == document);
    auto moved = std::move(copy);
    CHECK(copy.is_null() && moved == document);
    document["binary"] = Json::binary(grasp::json::Binary<P>(512, std::uint8_t{0x69}));
    CHECK(document["binary"].get_binary().size() == 512);
    CHECK(grasp::regionOf(document["binary"].get_binary().data()) == expected);
    CHECK(Json::parse("{invalid}", nullptr, false).is_discarded());
}

void json_contracts()
{
    const bool external = grasp::supports(grasp::Placement::RequireExternal);
    json_policy_contracts<grasp::Placement::Internal>(grasp::Region::Internal);
    json_policy_contracts<grasp::Placement::PreferExternal>(external ? grasp::Region::External : grasp::Region::Internal);
    if (external) json_policy_contracts<grasp::Placement::RequireExternal>(grasp::Region::External);
    {
        using Internal = grasp::json::Document<grasp::Placement::Internal>;
        using Preferred = grasp::json::Document<grasp::Placement::PreferExternal>;
        auto source = Internal::binary(grasp::json::Binary<grasp::Placement::Internal>{1,2,3}, 42);
        Preferred movedPolicy = source;
        CHECK(movedPolicy.is_binary() && movedPolicy.get_binary().has_subtype());
        CHECK(movedPolicy.get_binary().subtype() == 42 && movedPolicy.get_binary()[2] == 3);
        CHECK(movedPolicy.get_binary().data() != source.get_binary().data());
        CHECK(grasp::regionOf(movedPolicy.get_binary().data()) == (external ? grasp::Region::External : grasp::Region::Internal));
        Internal restored = movedPolicy;
        CHECK(restored.is_binary() && restored.get_binary().subtype() == 42);
        CHECK(grasp::regionOf(restored.get_binary().data()) == grasp::Region::Internal);
        nlohmann::json native = movedPolicy;
        CHECK(native.is_binary() && native.get_binary().subtype() == 42 && native.get_binary()[2] == 3);
        Internal fromNative = native;
        CHECK(fromNative.is_binary() && fromNative.get_binary().subtype() == 42);
        CHECK(grasp::regionOf(fromNative.get_binary().data()) == grasp::Region::Internal);
    }
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("grasp_qa", "GRASP_JSON_OK external=%d real_nlohmann=3.12.0", external);
}

struct Worker { grasp::FreeRTOS::Queue<unsigned>* output; unsigned value; };
void worker(void* opaque)
{
    auto& state = *static_cast<Worker*>(opaque);
    (void)state.output->send(state.value + static_cast<unsigned>(xPortGetCoreID()), pdMS_TO_TICKS(1000));
    for (;;) vTaskDelay(pdMS_TO_TICKS(1));
}
void freertos_contracts()
{
    using namespace grasp::FreeRTOS;
    auto queue = Queue<unsigned>::create({.length=4, .storagePlacement=grasp::Placement::Internal,
        .usage=QueueUsage::IsrAccessible});
    auto mutex = Mutex::create();
    auto binary = BinarySemaphore::create();
    auto counting = CountingSemaphore::create(3, 1);
    CHECK(queue && mutex && binary && counting);
    CHECK(mutex.lock(pdMS_TO_TICKS(100)));
    mutex.unlock();
    CHECK(binary.give() && binary.tryTake() && !binary.tryTake());
    CHECK(counting.tryTake() && !counting.tryTake());
    CHECK(counting.give() && counting.give() && counting.give() && !counting.give());
    Worker tinyState{&queue, 1};
    auto tinyTask = Task::create(worker, &tinyState, {.name="grasp_qa_tiny", .stackBytes=1});
    CHECK(!tinyTask);
    const auto core = configNUMBER_OF_CORES > 1 ? 1 : 0;
    for (unsigned i = 0; i != 10; ++i) {
        Worker state{&queue, 100 + i};
        auto task = Task::create(worker, &state, {.name="grasp_qa_worker", .stackBytes=4096,
            .priority=2, .affinity=i == 0 ? NoAffinity : core});
        CHECK(task);
        CHECK(task.stackRegion() == grasp::Region::Internal);
        unsigned received = 0;
        CHECK(queue.receive(received, pdMS_TO_TICKS(1000)));
        CHECK(i == 0 ? received >= state.value && received < state.value + configNUMBER_OF_CORES
                     : received == state.value + core);
        CHECK(task.stackHighWaterMarkBytes() > 0);
        task.reset();
        task.reset();
        CHECK(!task);
    }
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("grasp_qa", "GRASP_FREERTOS_OK task_cycles=10 worker_core=%d", core);
}
} // namespace

extern "C" void app_main()
{
    const auto started = esp_timer_get_time();
    grasp::resetAllocationDiagnostics();
    memory_contracts();
    container_contracts();
    json_contracts();
    freertos_contracts();
    const auto diagnostics = grasp::allocationDiagnostics();
    CHECK(grasp::advancedDiagnosticsEnabled());
    CHECK(diagnostics.successes > 500 && diagnostics.failures > 0 && diagnostics.invalidRequests > 0);
    CHECK(diagnostics.attempts == diagnostics.successes + diagnostics.failures);
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("grasp_qa", "GRASP_FIRMWARE_DONE checks=%u attempts=%u duration_us=%lld", checks,
        static_cast<unsigned>(diagnostics.attempts), esp_timer_get_time() - started);
}

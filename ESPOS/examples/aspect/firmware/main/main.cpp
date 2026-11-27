#include <Aspect.h>
#include "esp_log.h"
#include "esp_timer.h"

namespace {
constexpr char tag[] = "aspect_example";
struct Modules {
    bool storage = false;
    bool network = false;
    bool link = false;
    bool service = false;
};

bool wait_for(Aspect& lifecycle, AspectState wanted, std::uint32_t milliseconds)
{
    const auto deadline = esp_timer_get_time() + static_cast<std::int64_t>(milliseconds) * 1000;
    do {
        if (lifecycle.state() == wanted) return true;
        if (lifecycle.state() == AspectState::Failed) return false;
        vTaskDelay(1);
    } while (esp_timer_get_time() < deadline);
    return false;
}

bool demonstrate()
{
    Modules modules; // Outlives the later-declared owner and all its callbacks.
    Aspect lifecycle;
    AspectConfig config;
    config.stackSizeBytes = 8192;
    config.maxNodes = 4;
    config.maxDependenciesPerNode = 2;
    if (!lifecycle.init(config)) return false;
    lifecycle.onChange([](AspectChange event) {
        ESP_LOGI(tag, "state=%u node=%s result=%u",
            static_cast<unsigned>(event.state), event.nodeName ? event.nodeName : "-",
            static_cast<unsigned>(event.result.status));
    });
    lifecycle.onReady([] { ESP_LOGI(tag, "Application graph ready"); });
    lifecycle.onFailed([](AspectResult result) {
        ESP_LOGE(tag, "Startup failed: %s", result.message);
    });
    auto storage = lifecycle.add("storage", [&] { modules.storage = true; },
        [&] { modules.storage = false; });
    auto network = lifecycle.add("network", [&] { modules.network = true; },
        [&] { modules.network = false; })
        .depends("storage")
        .start([&] { modules.link = true; }, [&] { modules.link = false; });
    auto link = lifecycle.addGroup("link").depends("network")
        .condition([&] { return modules.link; }, 2000).conditionPollInterval(20);
    auto service = lifecycle.add("service", [] { /* Prepare without using the link. */ },
        [] { /* Release prepared service resources. */ })
        .depends("link")
        .start([&] {
            modules.service = modules.link;
            return modules.service;
        }, [&] { modules.service = false; });
    if (!storage || !network || !link || !service) return false;

    if (!lifecycle.pause("Demonstration pause before boot") || !lifecycle.start()) return false;
    vTaskDelay(pdMS_TO_TICKS(30) ? pdMS_TO_TICKS(30) : 1);
    if (!lifecycle.isPaused() || !lifecycle.resume()) return false;
    if (!wait_for(lifecycle, AspectState::Ready, 5000)) return false;
    if (!lifecycle.stop() || !wait_for(lifecycle, AspectState::Stopped, 5000)) return false;
    if (!lifecycle.start() || !wait_for(lifecycle, AspectState::Ready, 5000)) return false;
    if (!lifecycle.end(5000)) return false;
    const auto diagnostics = lifecycle.getDiagnostics();
    ESP_LOGI(tag, "boot_count=%u stack_free_min=%u bytes", diagnostics.bootCount,
        static_cast<unsigned>(diagnostics.stackHighWaterMarkBytes));
    return lifecycle.state() == AspectState::Ended;
}
} // namespace

extern "C" void app_main()
{
    if (demonstrate()) ESP_LOGI(tag, "ASPECT_EXAMPLE_OK");
    else ESP_LOGE(tag, "Aspect example failed");
}

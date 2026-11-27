#include <Vault.h>
#include "bootloader_random.h"
#include "esp_random.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr char tag[] = "vault_example";

// The application owns the SDK entropy source. This callback may only be used
// inside the explicit enabled interval below, before conflicting peripherals.
struct EntropyContext { bool enabled = false; };
bool fill_from_enabled_hardware(std::uint8_t* output, std::size_t size, void* opaque) noexcept
{
    auto& context = *static_cast<EntropyContext*>(opaque);
    if (!context.enabled || !output || size == 0) return false;
    esp_fill_random(output, size);
    return true;
}

bool demonstrate()
{
    Vault hasher;
    EntropyContext entropy;
    VaultConfig config;
    config.randomFill = fill_from_enabled_hardware;
    config.randomContext = &entropy;
    if (!hasher.init(config)) {
        ESP_LOGE(tag, "Vault initialization failed");
        return false;
    }
    bootloader_random_enable();
    entropy.enabled = true;
    const auto salt = hasher.genSalt();
    entropy.enabled = false;
    bootloader_random_disable();
    if (!salt) {
        ESP_LOGE(tag, "Salt generation failed: %s", salt.message);
        return false;
    }
    // Only example input; an application supplies its own mutable password.
    constexpr char password[] = "a demonstration password";
    const auto record = hasher.hash(password, salt.value);
    if (!record) {
        ESP_LOGE(tag, "Hash generation failed: %s", record.message);
        return false;
    }
    VaultCompareOperation operation;
    const auto begun = hasher.beginCompare(operation, password, record.value);
    if (!begun) {
        ESP_LOGE(tag, "Verification failed: %s", begun.message);
        return false;
    }
    auto step = operation.step(128);
    while (step.inProgress()) {
        vTaskDelay(1);
        step = operation.step(128);
    }
    if (step.completed() && step.match) ESP_LOGI(tag, "VAULT_FIRMWARE_EXAMPLE_OK");
    else ESP_LOGE(tag, "Verification did not match");
    return step.completed() && step.match;
}

void task_entry(void*)
{
    // Returning from demonstrate destroys every C++ owner before self-deletion.
    (void)demonstrate();
    vTaskDelete(nullptr);
}
} // namespace

extern "C" void app_main()
{
    // app_main may return; a static worker stack remains alive for the demo.
    static StaticTask_t control;
    alignas(portBYTE_ALIGNMENT) static StackType_t stack[8192 / sizeof(StackType_t)];
    // Background priority leaves the SDK idle task opportunities to run while
    // the synchronous PBKDF2 call computes; do not run it on the cron dispatcher.
    if (!xTaskCreateStatic(task_entry, "vault_example", sizeof(stack), nullptr, tskIDLE_PRIORITY, stack, &control))
        ESP_LOGE(tag, "Could not create the example task");
}

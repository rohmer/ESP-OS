#include <ESPHomeAPI.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <nvs_flash.h>
#include <protocol_examples_common.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>
#include <cstdio>

using namespace espos::esphome_api;
namespace {
constexpr const char* Tag = "esphome_example";
bool relay = false;
bool setRelay(void*, bool value) noexcept {
    relay = value; // Replace with an actual GPIO driver write and check its result.
    ESP_LOGI(Tag, "Demo relay %s", value ? "on" : "off"); return true;
}
bool check(Result result) {
    if (result) return true;
    ESP_LOGE(Tag, "API: %s", errorName(result.error)); return false;
}
}
extern "C" void app_main() {
    Config config;
    config.name = "esp-os-example"; config.friendlyName = "ESP-OS API example";
    if (!parseEncryptionKey(CONFIG_EXAMPLE_ESPHOME_KEY, config.noisePsk)) {
        ESP_LOGE(Tag, "Configure a unique Noise key in menuconfig before running"); return;
    }
    // This example intentionally keeps NVS intact on initialization failures.
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(example_connect());
    std::uint8_t bytes[6]{};
    auto* network = esp_netif_get_default_netif();
    if (!network) { ESP_LOGE(Tag, "No default network interface"); return; }
    ESP_ERROR_CHECK(esp_netif_get_mac(network, bytes));
    char identity[18]{};
    std::snprintf(identity, sizeof identity, "%02X:%02X:%02X:%02X:%02X:%02X", bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]);
    config.macAddress = identity;
    Server server;
    Entity uptime;
    uptime.type = EntityType::Sensor; uptime.key = entityKey("uptime"); uptime.objectId = "uptime";
    uptime.name = "Uptime"; uptime.unit = "s"; uptime.accuracyDecimals = 0; uptime.deviceClass = "duration";
    Entity output;
    output.type = EntityType::Switch; output.key = entityKey("relay"); output.objectId = "relay";
    output.name = "Demo relay"; output.write = setRelay;
    if (!check(server.addEntity(uptime)) || !check(server.addEntity(output)) ||
        !check(server.publishSwitch(output.key, false)) || !check(server.begin(config))) return;
    ESP_LOGI(Tag, "Native API listening on port %u", server.port());
    for (;;) {
        if (!check(server.publishSensor(uptime.key, static_cast<float>(esp_timer_get_time() / 1000000))) || !check(server.poll())) return;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

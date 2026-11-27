#include "../../common/CounterModel.h"
#include <lwm2m/UdpTransport.h>
#include <cstdio>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <nvs_flash.h>
#include <protocol_examples_common.h>
#include <sdkconfig.h>
#include <string_view>

namespace {
constexpr const char* tag = "lwm2m_example";
bool check(lwm2m::Result result, const char* operation) {
    if (result || result.status == lwm2m::Status::Timeout) return true;
    ESP_LOGE(tag, "%s: %s (status=%u coap=%u)", operation, result.message,
        static_cast<unsigned>(result.status), static_cast<unsigned>(result.coapCode));
    return false;
}

bool runDemo() {
    lwm2m::UdpTransport transport;
    lwm2m::UdpOptions udp;
    const auto host = std::string_view(CONFIG_LWM2M_EXAMPLE_HOST);
    const bool ipv6 = host.find(':') != std::string_view::npos;
    if (ipv6) udp.family = lwm2m::AddressFamily::IPv6;
    if (!check(transport.open(udp), "open UDP")) return false;
    lwm2m::Endpoint server;
    if (!check(transport.resolve(CONFIG_LWM2M_EXAMPLE_HOST, CONFIG_LWM2M_EXAMPLE_PORT, server), "resolve server")) return false;
    char uri[512];
    const auto size = std::snprintf(uri, sizeof(uri), "coap://%s%s%s:%u", ipv6 ? "[" : "",
        CONFIG_LWM2M_EXAMPLE_HOST, ipv6 ? "]" : "", static_cast<unsigned>(CONFIG_LWM2M_EXAMPLE_PORT));
    if (size < 0 || static_cast<std::size_t>(size) >= sizeof(uri)) return false;
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::Config config;
    config.endpointName = CONFIG_LWM2M_EXAMPLE_ENDPOINT;
    config.serverUri = uri;
    config.duplicateCacheEntries = 32;
    config.memoryBudgetBytes = 128 * 1024;
#if CONFIG_LWM2M_EXAMPLE_ALLOW_NOSEC
    config.allowInsecure = true;
#endif
    lwm2m::Client client;
    if (!check(client.configure(transport, server, config, resources), "configure")) return false;
    const auto start = esp_timer_get_time();
    auto nextLog = start;
    bool registered = false;
    while (esp_timer_get_time() - start < std::int64_t{CONFIG_LWM2M_EXAMPLE_SECONDS} * 1000000) {
        if (!check(client.poll(100), "poll")) return false;
        if (client.state() == lwm2m::State::Failed) { (void)check(client.lastResult(), "session"); return false; }
        if (client.registered()) {
            if (!registered) {
                ESP_LOGI(tag, "Registered endpoint %s", CONFIG_LWM2M_EXAMPLE_ENDPOINT);
                registered = true;
            }
            if (!check(model.flushNotifications(client), "notify")) return false;
        }
        if (esp_timer_get_time() >= nextLog) {
            const auto memory = client.memoryUsage();
            ESP_LOGI(tag, "state=%u counter=%lld memory=%u peak=%u blocks=%u",
                static_cast<unsigned>(client.state()), static_cast<long long>(model.counter),
                static_cast<unsigned>(memory.usedBytes), static_cast<unsigned>(memory.peakBytes),
                static_cast<unsigned>(memory.usedBlocks));
            nextLog = esp_timer_get_time() + 5000000;
        }
    }
    if (!registered) { ESP_LOGE(tag, "Registration was not acknowledged"); return false; }
    if (!check(client.deregister(), "deregister")) return false;
    const auto deadline = esp_timer_get_time() + 3000000;
    while (client.state() != lwm2m::State::Stopped && esp_timer_get_time() < deadline)
        if (!check(client.poll(100), "deregister poll")) return false;
    if (client.state() != lwm2m::State::Stopped) { ESP_LOGE(tag, "Deregistration was not acknowledged"); return false; }
    if (!check(client.reset(), "reset")) return false;
    ESP_LOGI(tag, "LWM2M_ESP_EXAMPLE_OK counter=%lld executions=%u", static_cast<long long>(model.counter), model.executeCount);
    return true;
}
}

extern "C" void app_main() {
    if (std::string_view(CONFIG_LWM2M_EXAMPLE_HOST) == "server.example.invalid") {
        ESP_LOGE(tag, "Configure the server and unique endpoint in menuconfig -> LwM2M example");
        return;
    }
#if !CONFIG_LWM2M_EXAMPLE_ALLOW_NOSEC
    ESP_LOGE(tag, "Explicitly enable NoSec for an isolated test server in menuconfig -> LwM2M example");
    return;
#endif
    // Preserve stored data on NVS errors; do not erase user flash automatically.
    auto status = nvs_flash_init();
    if (status == ESP_OK) status = esp_netif_init();
    if (status == ESP_OK) status = esp_event_loop_create_default();
    if (status == ESP_OK) status = example_connect();
    if (status != ESP_OK) { ESP_LOGE(tag, "Network initialization failed: %s", esp_err_to_name(status)); return; }
    (void)runDemo();
    status = example_disconnect();
    if (status != ESP_OK) ESP_LOGW(tag, "Network teardown: %s", esp_err_to_name(status));
}

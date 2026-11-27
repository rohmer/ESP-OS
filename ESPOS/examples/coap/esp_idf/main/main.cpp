#include <Coap.h>
#include <coap/UdpTransport.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <nvs_flash.h>
#include <protocol_examples_common.h>
#include <sdkconfig.h>

namespace {
constexpr const char* tag = "coap_example";
bool check(coap::Result result, const char* operation) {
    if (result) return true;
    ESP_LOGE(tag, "%s failed: %s (%u)", operation, result.message, static_cast<unsigned>(result.status));
    return false;
}
#if CONFIG_COAP_EXAMPLE_SERVER
void handler(const coap::Endpoint&, const coap::MessageView& request, coap::ResponseBuilder& response, void*) noexcept {
    std::size_t segments = 0;
    bool hello = false;
    for (std::size_t i = 0; i < request.optionCount; ++i) {
        if (request.options[i].number == coap::optionNumber(coap::OptionNumber::UriPath)) {
            ++segments;
            hello = coap::text(request.options[i].value) == "hello";
        }
    }
    if (!hello || segments != 1) { response.setCode(coap::Code::NotFound); return; }
    if (request.code != coap::Code::Get) { response.setCode(coap::Code::MethodNotAllowed); return; }
    (void)response.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::TextPlain));
    (void)response.setPayload(coap::bytes("Hello from ESP-OS"));
}
#endif
void demo() {
    coap::UdpTransport transport; // Must outlive the borrowed client/server.
    coap::UdpOptions options;
#if CONFIG_COAP_EXAMPLE_SERVER
    options.bindPort = CONFIG_COAP_EXAMPLE_PORT;
#endif
    if (!check(transport.open(options), "UDP open")) return;
#if CONFIG_COAP_EXAMPLE_SERVER
    coap::Server server;
    coap::ServerConfig config;
    config.duplicateEntries = 16;
    if (!check(server.configure(transport, config), "server configure")) return;
    ESP_LOGI(tag, "COAP_ESP_SERVER_READY UDP port %u", CONFIG_COAP_EXAMPLE_PORT);
    while (true) {
        const auto result = server.poll(handler, nullptr, 100);
        if (result.status == coap::Status::Timeout || result.status == coap::Status::Malformed ||
            result.status == coap::Status::MessageTooLarge || result.status == coap::Status::ResourceLimit) continue;
        if (!check(result, "server poll")) return;
    }
#else
    coap::Endpoint peer;
    if (!check(transport.resolve(CONFIG_COAP_EXAMPLE_HOST, CONFIG_COAP_EXAMPLE_PORT, peer), "resolve")) return;
    coap::Client client;
    coap::ClientConfig config;
    config.responseTimeoutMs = 15000;
    if (!check(client.configure(transport, peer, config), "client configure")) return;
    coap::UriOptions uri;
    if (!check(uri.parse("/hello"), "URI")) return;
    coap::Request request;
    request.options = uri.options();
    coap::Response response;
    if (!check(client.request(request, response), "GET /hello")) return;
    ESP_LOGI(tag, "Reply %u.%02u, %u bytes", coap::codeClass(response.code()),
        coap::codeDetail(response.code()), static_cast<unsigned>(response.payload().size()));
    // Poll while idle to acknowledge a retransmitted separate CON response.
    const auto until = coap::systemRuntime().nowMs() + 3000;
    while (coap::systemRuntime().nowMs() < until) {
        const auto result = client.poll(100);
        if (!result && result.status != coap::Status::Timeout) { (void)check(result, "idle poll"); return; }
    }
    ESP_LOGI(tag, "COAP_ESP_EXAMPLE_DONE");
#endif
}
} // namespace
extern "C" void app_main() {
#if CONFIG_COAP_EXAMPLE_CLIENT
    if (std::string_view(CONFIG_COAP_EXAMPLE_HOST) == "peer.example.invalid") {
        ESP_LOGE(tag, "Set the server host in menuconfig -> CoAP example before running");
        return;
    }
#endif
    // Preserve application NVS on failure; no automatic erase.
    auto result = nvs_flash_init();
    if (result == ESP_OK) result = esp_netif_init();
    if (result == ESP_OK) result = esp_event_loop_create_default();
    if (result == ESP_OK) result = example_connect();
    if (result != ESP_OK) { ESP_LOGE(tag, "Network setup failed: %s", esp_err_to_name(result)); return; }
    // Networking also establishes the SDK's usual hardware entropy prerequisites.
    demo();
    result = example_disconnect();
    if (result != ESP_OK) ESP_LOGW(tag, "Network teardown: %s", esp_err_to_name(result));
}

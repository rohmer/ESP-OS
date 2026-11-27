#include "../../common/CounterModel.h"
#include <lwm2m/DtlsTransport.h>
#include <lwm2m/NvsProvisioningStore.h>
#include <lwm2m/UdpTransport.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <protocol_examples_common.h>
#include <sdkconfig.h>
#include <string_view>

namespace {
constexpr const char* tag = "lwm2m_secure";

bool check(lwm2m::Result result, const char* operation) {
    if (result) return true;
    ESP_LOGE(tag, "%s: %s (status=%u coap=%u)", operation, result.message,
        static_cast<unsigned>(result.status), static_cast<unsigned>(result.coapCode));
    return false;
}

// Only this application/factory account owns these initial credentials. The
// example opens the factory namespace read-only and never creates or erases it.
struct FactoryCredentials {
    std::array<std::uint8_t, lwm2m::MaxPskIdentityBytes> identity{};
    std::array<std::uint8_t, lwm2m::MaxPskKeyBytes> key{};
    std::size_t identitySize{}, keySize{};

    ~FactoryCredentials() { clear(); }
    void clear() noexcept {
        volatile std::uint8_t* bytes = identity.data();
        for (std::size_t index = 0; index < identity.size(); ++index) bytes[index] = 0;
        bytes = key.data();
        for (std::size_t index = 0; index < key.size(); ++index) bytes[index] = 0;
        identitySize = keySize = 0;
    }
    esp_err_t load() noexcept {
        clear();
        nvs_handle_t handle{};
        auto error = nvs_open("lwm2m_factory", NVS_READONLY, &handle);
        if (error != ESP_OK) return error;
        error = nvs_get_blob(handle, "identity", nullptr, &identitySize);
        if (error == ESP_OK) error = nvs_get_blob(handle, "psk", nullptr, &keySize);
        if (error == ESP_OK && (!identitySize || identitySize > identity.size() ||
            keySize < lwm2m::MinPskKeyBytes || keySize > key.size())) error = ESP_ERR_INVALID_SIZE;
        if (error == ESP_OK) {
            auto capacity = identity.size();
            error = nvs_get_blob(handle, "identity", identity.data(), &capacity);
            if (error == ESP_OK && capacity != identitySize) error = ESP_ERR_INVALID_SIZE;
        }
        if (error == ESP_OK) {
            auto capacity = key.size();
            error = nvs_get_blob(handle, "psk", key.data(), &capacity);
            if (error == ESP_OK && capacity != keySize) error = ESP_ERR_INVALID_SIZE;
        }
        nvs_close(handle);
        if (error != ESP_OK) clear();
        return error;
    }
    lwm2m::SecurityConfig security() const noexcept {
        return {lwm2m::SecurityMode::PreSharedKey, {identity.data(), identitySize}, {key.data(), keySize}};
    }
};

#if CONFIG_LWM2M_SECURE_DIRECT_PSK
bool rememberPreconfigured(lwm2m::NvsProvisioningStore& store, const lwm2m::Config& config) {
    lwm2m::ProvisionedServer record;
    if (config.serverUri.size() > lwm2m::MaxServerUriBytes) return false;
    std::memcpy(record.serverUri.data(), config.serverUri.data(), config.serverUri.size());
    record.uriSize = static_cast<std::uint16_t>(config.serverUri.size());
    record.mode = lwm2m::SecurityMode::PreSharedKey;
    record.securityInstanceId = config.securityInstanceId; record.serverInstanceId = config.serverInstanceId;
    record.shortServerId = config.shortServerId; record.lifetimeSeconds = config.lifetimeSeconds;
    std::copy(config.security.identity.begin(), config.security.identity.end(), record.identity.begin());
    record.identitySize = static_cast<std::uint16_t>(config.security.identity.size());
    std::copy(config.security.key.begin(), config.security.key.end(), record.key.begin());
    record.keySize = static_cast<std::uint16_t>(config.security.key.size());
    return check(store.commit(record), "commit authenticated preconfigured profile");
}
#endif

bool service(lwm2m::NvsProvisioningStore& store, FactoryCredentials& factory,
    bool factoryReady, lwm2m::AddressFamily family) {
    lwm2m::UdpTransport raw;
    lwm2m::UdpOptions udp; udp.family = family;
    if (!check(raw.open(udp), "open UDP")) return false;
    lwm2m::DtlsTransport transport;
    if (!check(transport.configure(raw), "configure DTLS")) return false;
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::Config config;
    config.endpointName = CONFIG_LWM2M_SECURE_ENDPOINT;
    config.security.mode = lwm2m::SecurityMode::PreSharedKey;
    config.memoryBudgetBytes = 128 * 1024;
    config.duplicateCacheEntries = 32;
    config.shortServerId = CONFIG_LWM2M_SECURE_SERVER_ID;
    lwm2m::Client client;

    // Only an empty management store permits the factory path. Corrupt records,
    // failed authentication, resolver failures and other errors stop the run.
    auto result = client.restore(transport, config, store, resources);
    if (result.status == lwm2m::Status::NotReady) {
        if (!factoryReady) { ESP_LOGE(tag, "Management profile changed during startup; explicit recovery is required"); return false; }
        lwm2m::Endpoint server;
        if (!check(raw.resolve(CONFIG_LWM2M_SECURE_HOST, CONFIG_LWM2M_SECURE_PORT, server), "resolve factory server")) return false;
        char uri[lwm2m::MaxServerUriBytes + 1]{};
        const bool ipv6 = family == lwm2m::AddressFamily::IPv6;
        const auto size = std::snprintf(uri, sizeof(uri), "coaps://%s%s%s:%u", ipv6 ? "[" : "",
            CONFIG_LWM2M_SECURE_HOST, ipv6 ? "]" : "", static_cast<unsigned>(CONFIG_LWM2M_SECURE_PORT));
        if (size <= 0 || static_cast<std::size_t>(size) >= sizeof(uri)) { ESP_LOGE(tag, "Factory URI exceeds the supported size"); return false; }
        config.serverUri = uri;
        config.security = factory.security();
#if CONFIG_LWM2M_SECURE_BOOTSTRAP
        result = client.configureBootstrap(transport, server, config, store, resources);
#else
        result = client.configure(transport, server, config, resources);
        // Persist direct-mode credentials only after DTLS authenticates the
        // configured management peer. Never write the factory namespace.
        if (result && !rememberPreconfigured(store, config)) return false;
#endif
    }
    if (!check(result, "restore or establish secure session")) return false;
    factory.clear();
    config.security.identity = {}; config.security.key = {};
    const auto registrationDeadline = esp_timer_get_time() + std::int64_t{90000000};
    auto deadline = registrationDeadline;
    auto nextLog = esp_timer_get_time();
    bool registered = false;
    while (esp_timer_get_time() < deadline) {
        if (!check(client.poll(100), "poll")) return false;
        if (client.state() == lwm2m::State::Failed) { (void)check(client.lastResult(), "session"); return false; }
        if (client.registered()) {
            if (!registered) {
                registered = true;
                deadline = esp_timer_get_time() + std::int64_t{CONFIG_LWM2M_SECURE_SECONDS} * 1000000;
                ESP_LOGI(tag, "LWM2M_SECURE_ESP_REGISTERED endpoint=%s", CONFIG_LWM2M_SECURE_ENDPOINT);
            }
            if (!check(model.flushNotifications(client), "notify")) return false;
        }
        if (esp_timer_get_time() >= nextLog) {
            const auto memory = client.memoryUsage();
            ESP_LOGI(tag, "state=%u counter=%lld memory=%u peak=%u blocks=%u",
                static_cast<unsigned>(client.state()), static_cast<long long>(model.counter),
                static_cast<unsigned>(memory.usedBytes), static_cast<unsigned>(memory.peakBytes), static_cast<unsigned>(memory.usedBlocks));
            nextLog = esp_timer_get_time() + 5000000;
        }
    }
    if (!registered) { ESP_LOGE(tag, "Registration was not acknowledged before the deadline"); return false; }
    if (!check(client.deregister(), "deregister")) return false;
    const auto stopAt = esp_timer_get_time() + 3000000;
    while (client.state() != lwm2m::State::Stopped && esp_timer_get_time() < stopAt)
        if (!check(client.poll(100), "deregister poll")) return false;
    if (client.state() != lwm2m::State::Stopped) { ESP_LOGE(tag, "Deregistration was not acknowledged"); return false; }
    if (!check(client.reset(), "reset")) return false;
    ESP_LOGI(tag, "LWM2M_SECURE_ESP_EXAMPLE_OK counter=%lld executions=%u", static_cast<long long>(model.counter), model.executeCount);
    return true;
}

bool run() {
    lwm2m::NvsProvisioningStore store;
    if (!check(store.open("lwm2m_demo"), "open management store")) return false;
    lwm2m::ProvisionedServer saved;
    const auto stored = store.load(saved);
    FactoryCredentials factory;
    bool factoryReady = false;
    lwm2m::AddressFamily family = lwm2m::AddressFamily::IPv4;
    if (stored) {
        if (saved.mode != lwm2m::SecurityMode::PreSharedKey) {
            ESP_LOGE(tag, "Stored profile is not DTLS/PSK; explicit recovery is required"); return false;
        }
        if (saved.uri().starts_with("coaps://[")) family = lwm2m::AddressFamily::IPv6;
        saved.clear();
    } else if (stored.status == lwm2m::Status::NotReady) {
        if (std::string_view(CONFIG_LWM2M_SECURE_HOST) == "server.example.invalid") {
            ESP_LOGE(tag, "Configure the factory server and unique endpoint in Secure LwM2M example"); return false;
        }
        const auto loaded = factory.load();
        if (loaded != ESP_OK) {
            ESP_LOGE(tag, "Factory credentials are unavailable or invalid: %s", esp_err_to_name(loaded)); return false;
        }
        factoryReady = true;
        if (std::string_view(CONFIG_LWM2M_SECURE_HOST).find(':') != std::string_view::npos) family = lwm2m::AddressFamily::IPv6;
    } else return check(stored, "load management profile");
    // Storage and factory-credential preflight completes before networking.
    auto error = esp_netif_init();
    if (error == ESP_OK) error = esp_event_loop_create_default();
    if (error == ESP_OK) error = example_connect();
    if (error != ESP_OK) { ESP_LOGE(tag, "Network initialization failed: %s", esp_err_to_name(error)); return false; }
    const bool passed = service(store, factory, factoryReady, family);
    error = example_disconnect();
    if (error != ESP_OK) ESP_LOGW(tag, "Network teardown: %s", esp_err_to_name(error));
    return passed;
}
}

extern "C" void app_main() {
    // NVS maintenance and encryption provisioning belong to the application or
    // factory process. Preserve flash on initialization errors; never erase it.
    const auto error = nvs_flash_init();
    if (error != ESP_OK) { ESP_LOGE(tag, "NVS initialization failed: %s", esp_err_to_name(error)); return; }
    (void)run();
}

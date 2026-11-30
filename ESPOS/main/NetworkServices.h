// ESPOS_NETWORK_SERVICES_STARTUP v1
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include "esp_err.h"

namespace espos::network_services {
struct DdnsSettings {
    bool enabled{};
    std::string_view server{}, zone{}, hostname{};
    std::uint16_t port{53};
    std::uint32_t ttl_seconds{300}, refresh_seconds{300}, timeout_ms{3000};
    bool tcp{true}, allow_unsigned_updates{};
};
struct UpnpSettings {
    bool enabled{};
    std::string_view device_name{"ESP-OS"};
    std::uint16_t http_port{8080};
    std::uint32_t max_age_seconds{1800};
};
struct Settings { DdnsSettings ddns{}; UpnpSettings upnp{}; };
struct Network {
    bool usable{};
    std::array<std::uint8_t,4> ipv4{};
    std::array<char,8> interface_name{};
    std::uint32_t generation{}; // Changes on IP events/reconnect, even for the same IP.
    bool operator==(const Network&) const noexcept = default;
};
enum class State : std::uint8_t { Stopped, WaitingForIp, Running, Retrying, Stopping };
struct Snapshot {
    State state{State::Stopped};
    bool worker_ready{}, ddns_in_flight{}, upnp_active{};
    esp_err_t ddns_error{ESP_OK}, upnp_error{ESP_OK};
    std::uint32_t ddns_attempts{}, ddns_successes{}, upnp_starts{}, reconnects{};
    std::uint64_t next_ddns_ms{}, next_upnp_ms{};
};
// A process-lifetime vendor-scoped UUIDv8 derived from the hardware MAC.
// Contains the MAC, so it is an identifier, not a secret or authentication token.
void hardware_uuid(std::span<const std::uint8_t,6> mac, std::span<char,37> output) noexcept;

namespace detail {
// Actual worker logic is portable for deterministic tests. Calls are serialized.
// Backend DDNS submission is asynchronous; poll returns NOT_FINISHED until the
// finite socket exchange completes. No adapter borrows a transient Network.
class Backend {
public:
    virtual ~Backend() = default;
    virtual esp_err_t submit_ddns(const DdnsSettings&, const Network&) noexcept = 0;
    virtual esp_err_t poll_ddns() noexcept = 0;
    // start may partially acquire resources; stop is required even on failure.
    virtual esp_err_t start_upnp(const UpnpSettings&, const Network&, std::uint64_t now_ms) noexcept = 0;
    virtual esp_err_t poll_upnp(std::uint64_t now_ms) noexcept = 0;
    virtual esp_err_t stop_upnp() noexcept = 0;
};
class Controller final {
    Backend& backend_;
    Settings settings_{}; // Strings have process lifetime, generated configuration.
    Network network_{}, ddns_network_{};
    Snapshot status_{};
    std::uint32_t ddns_backoff_{1000}, upnp_backoff_{1000};
    bool enabled_{}, upnp_owned_{}, upnp_retiring_{};
    void retire_upnp(std::uint64_t) noexcept;
public:
    explicit Controller(Backend& backend) noexcept : backend_(backend) {}
    [[nodiscard]] esp_err_t begin(Settings) noexcept;
    void request_stop() noexcept;
    void step(std::uint64_t now_ms, Network) noexcept;
    [[nodiscard]] Snapshot snapshot() const noexcept { return status_; }
    [[nodiscard]] bool stopped() const noexcept { return status_.state == State::Stopped; }
};
} // namespace detail

// ESP-IDF application/Aspect task APIs. Fixed process-owned workers are parked
// and reused on stop; no recycled static TCBs. begin accepts work, poll confirms
// the workers/event watches are ready. Remote DNS/network outages are reflected
// in snapshot/retry logs and do not prevent the application from booting.
// Serialize begin/stop; poll/snapshot are safe from other application tasks.
[[nodiscard]] esp_err_t begin() noexcept;
[[nodiscard]] esp_err_t poll() noexcept;
[[nodiscard]] esp_err_t stop(std::uint32_t timeout_ms = 5000) noexcept;
[[nodiscard]] Snapshot snapshot() noexcept;
} // namespace espos::network_services

// ESPOS_MQTT_STARTUP v1
#pragma once
#include <mqtt_agent/Agent.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <string_view>
#include "esp_err.h"

namespace espos::mqtt_startup {
struct Settings {
    std::string_view host{},client_id{},username{},password{},server_name{},ca_pem{};
    std::uint16_t port{8883},keepalive_seconds{60};
    std::uint32_t connect_timeout_ms{5000},retry_seconds{5},poll_interval_ms{20};
    bool tls{true},allow_plaintext_credentials{};
};
struct Network {
    bool usable{},clock_ready{};
    std::array<std::uint8_t,4> ipv4{};
    std::uint32_t generation{};
};
enum class State:std::uint8_t {Stopped,WaitingForIp,WaitingForTime,Connecting,Connected,Retrying,Stopping};
struct Snapshot {
    State state{State::Stopped};bool worker_ready{},agent_owned{};
    esp_err_t last_error{ESP_OK};
    std::uint32_t attempts{},connections{},reconnects{};
    std::uint64_t next_attempt_ms{};
};
void hardware_client_id(std::span<const std::uint8_t,6>,std::span<char,20>) noexcept;
namespace detail {
enum class LinkEvent:std::uint8_t {Other,GotIp,LostIp,Disconnected};
// The SDK supplies its real GOT_IP type; native tests exercise the same policy
// with poison/NULL lost-IP payloads. Only GOT_IP may inspect event data.
template<class GotIpEvent>
bool observe_station_event(std::atomic<std::uint32_t>& generation,LinkEvent event,
                           const void* payload,const void* owned_netif)noexcept {
    if(event==LinkEvent::LostIp || event==LinkEvent::Disconnected){++generation;return true;}
    if(event!=LinkEvent::GotIp || !payload || !owned_netif)return false;
    if(static_cast<const GotIpEvent*>(payload)->esp_netif!=owned_netif)return false;
    ++generation;return true;
}
// Single manager owner. Connect may block for bounded resolver/TLS/CONNECT
// deadlines. It may partially acquire resources even on failure. Agent owns
// all Client polling/keepalive while running; this manager only reads its status.
class Backend {
public:
    virtual ~Backend()=default;
    virtual esp_err_t connect(const Settings&,const Network&) noexcept=0;
    virtual std::uint64_t completion_time_ms() noexcept=0;
    virtual bool agent_connected() noexcept=0;
    virtual esp_err_t join_agent() noexcept=0; // Nonblocking: TIMEOUT means retain ownership.
    virtual esp_err_t close_client_transport() noexcept=0; // Only after successful join.
};
class Controller final {
    Backend& backend_;
    Settings settings_{};Network network_{};Snapshot status_{};
    std::uint32_t backoff_ms_{5000};
    bool enabled_{},owned_{},retiring_{},joined_{},seen_connection_{};
    void retire(std::uint64_t) noexcept;
    void retry(std::uint64_t,esp_err_t) noexcept;
public:
    explicit Controller(Backend& backend) noexcept:backend_(backend){}
    [[nodiscard]] esp_err_t begin(Settings) noexcept; // Settings strings have process lifetime.
    void request_stop() noexcept;
    void step(std::uint64_t now_ms,Network) noexcept;
    [[nodiscard]] Snapshot snapshot()const noexcept{return status_;}
    [[nodiscard]] bool stopped()const noexcept{return status_.state==State::Stopped;}
};
}

// Configured automatic manager; lifecycle calls are serialized by Aspect.
// Worker readiness permits application boot during broker/DNS/TLS outages.
[[nodiscard]] esp_err_t begin() noexcept;
[[nodiscard]] esp_err_t poll() noexcept;
void request_stop() noexcept; // Safe from message/completion callbacks.
void request_reload() noexcept; // Reload after joining the old session.
[[nodiscard]] esp_err_t stop(std::uint32_t timeout_ms=5000) noexcept;
[[nodiscard]] Snapshot snapshot() noexcept;
// Process-owned object. Application code may enqueue publish/subscribe/unsubscribe
// and inspect status. Do not call Agent.start/stop/requestStop or destroy it:
// this manager exclusively owns lifecycle and reconnect. Queued commands can
// complete as cancelled during reconnect; resubscribe on each connection.
[[nodiscard]] mqtt_agent::Agent& configured_mqtt_agent() noexcept;
// Weak, process-lifetime application hooks, invoked on the Agent worker. Views
// expire on return. Keep them short; queueing replies is safe. Do not block on
// lifecycle, destroy owners, retain payload views, or touch the private Client.
void on_message(const mqtt::Message&) noexcept;
void on_completion(const mqtt_agent::Completion&) noexcept;
} // namespace espos::mqtt_startup

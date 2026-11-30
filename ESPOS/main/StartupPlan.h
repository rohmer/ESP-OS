#pragma once

#include <Aspect.h>
#include <array>
#include <atomic>
#include <cstddef>
#include "esp_err.h"

namespace espos::startup {

enum class Profile { Minimal, Full };
enum class Service : std::size_t {
    Sdk, Display, Cron, TraceCapture, Storage, TraceStream, Settings, Diagnostics,
    AppState, Drivers, Trie, Ui, Wifi, Sntp, NetworkServices, Mqtt, Http, Mdns, Ota,
    Outbox, Application, Count
};
inline constexpr auto service_count = static_cast<std::size_t>(Service::Count);
static_assert(service_count <= 32, "Startup prerequisite mask capacity exceeded");

struct Features {
    Profile profile = Profile::Minimal;
    bool trace_capture = false;
    bool display = false;
    bool storage = false;
    bool trace_stream = false;
    bool ui = false;
    bool wifi = false;
    bool sntp = false;
    bool network_services = false;
    bool mqtt = false;
    bool settings = false, diagnostics = false, app_state = false, http = false;
    bool mdns = false, ota = false, outbox = false;
    std::uint32_t sntp_readiness_timeout_ms = 20000;
    // Pending runtime credentials and the last verified station each receive
    // a bounded attempt, followed by setup-AP initialization.
    std::uint32_t wifi_readiness_timeout_ms = 65000;
    // Interactive graphical Wi-Fi provisioning has no group deadline; the
    // driver adapter retains bounded scan/connection deadlines independently.
    std::uint32_t readiness_timeout_ms = 35000;
    std::uint32_t application_timeout_ms = 0; // Zero uses the normal readiness timeout.
    std::uint32_t poll_interval_ms = 20;
};

/** Adapters have process lifetime and run on the Aspect worker, not an ISR.
 * start() accepts work; poll() returns OK only when usable, NOT_FINISHED while
 * pending, or a stable terminal error. stop() must also clean up a partial start.
 * The context is borrowed until the Aspect worker has been joined.
 */
struct ServiceHooks {
    void* context = nullptr;
    esp_err_t (*start)(void*, Service) = nullptr;
    esp_err_t (*poll)(void*, Service) = nullptr;
    esp_err_t (*stop)(void*, Service) = nullptr;
};

/** Builds the actual boot graph. Fixed adapter/status storage; Aspect owns its
 * graph through Grasp. Register once before start(), then keep this alive through
 * Aspect::end(). Registration and destruction require external serialization.
 */
class StartupPlan final {
public:
    aspect::AspectResult register_graph(aspect::Aspect&, Features, ServiceHooks);
    bool enabled(Service service) const noexcept;
    esp_err_t last_error(Service service) const noexcept;
    esp_err_t cleanup_error(Service service) const noexcept;
    // After Failed/Stopped, retry retained built-in cleanup before a deliberate
    // restart. Never call concurrently with the Aspect worker/lifecycle control.
    esp_err_t retry_cleanup();
    bool has_retained_resources() const noexcept;
    std::size_t node_count() const noexcept;
    static const char* name(Service service) noexcept;
    static const char* ready_name(Service service) noexcept;
private:
    aspect::AspectResult start(Service);
    bool settled(Service);
    aspect::AspectResult ready(Service);
    aspect::AspectResult stop(Service);
    Features features_{};
    ServiceHooks hooks_{};
    bool registered_ = false;
    aspect::Aspect* lifecycle_ = nullptr;
    std::array<std::uint32_t, service_count> prerequisites_{};
    std::array<std::atomic<bool>, service_count> acquired_{};
    std::array<std::atomic<esp_err_t>, service_count> errors_{};
    std::array<std::atomic<esp_err_t>, service_count> cleanup_errors_{};
};
} // namespace espos::startup

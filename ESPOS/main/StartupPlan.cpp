#include "StartupPlan.h"

namespace espos::startup {
namespace {
struct Names { const char* service; const char* settled; const char* ready; };
constexpr Names names[] = {
    {"sdk", "sdk.settled", "sdk.ready"},
    {"display", "display.settled", "display.ready"},
    {"cron", "cron.settled", "cron.ready"},
    {"trace.capture", "trace.capture.settled", "trace.capture.ready"},
    {"storage", "storage.settled", "storage.ready"},
    {"trace.stream", "trace.stream.settled", "trace.stream.ready"},
    {"settings", "settings.settled", "settings.ready"},
    {"diagnostics", "diagnostics.settled", "diagnostics.ready"},
    {"state", "state.settled", "state.ready"},
    {"drivers", "drivers.settled", "drivers.ready"},
    {"trie", "trie.settled", "trie.ready"},
    {"ui", "ui.settled", "ui.ready"},
    {"wifi", "wifi.settled", "wifi.ready"},
    {"sntp", "sntp.settled", "sntp.ready"},
    {"network.services", "network.services.settled", "network.services.ready"},
    {"mqtt", "mqtt.settled", "mqtt.ready"},
    {"http", "http.settled", "http.ready"},
    {"mdns", "mdns.settled", "mdns.ready"},
    {"ota", "ota.settled", "ota.ready"},
    {"outbox", "outbox.settled", "outbox.ready"},
    {"application", "application.settled", "application.ready"}
};
constexpr auto index(Service service) { return static_cast<std::size_t>(service); }
constexpr auto failure(const char* text) {
    return aspect::AspectResult{false, aspect::AspectStatus::CallbackFailed, text};
}
}

const char* StartupPlan::name(Service service) noexcept {
    return index(service) < service_count ? names[index(service)].service : "unknown";
}
const char* StartupPlan::ready_name(Service service) noexcept {
    return index(service) < service_count ? names[index(service)].ready : "unknown.ready";
}
bool StartupPlan::enabled(Service service) const noexcept {
    switch (service) {
    case Service::Sdk: case Service::Cron: case Service::Application: return true;
    case Service::Display: return features_.display;
    case Service::TraceCapture: return features_.trace_capture;
    case Service::Storage: return features_.storage;
    case Service::TraceStream: return features_.trace_stream;
    case Service::Drivers: case Service::Trie: return features_.profile == Profile::Full;
    case Service::Ui: return features_.profile == Profile::Full && features_.ui;
    case Service::Wifi: return features_.wifi;
    case Service::Sntp: return features_.sntp;
    case Service::NetworkServices: return features_.network_services;
    case Service::Mqtt: return features_.mqtt;
    case Service::Settings: return features_.settings;
    case Service::Diagnostics: return features_.diagnostics;
    case Service::AppState: return features_.app_state;
    case Service::Http: return features_.http;
    case Service::Mdns: return features_.mdns;
    case Service::Ota: return features_.ota;
    case Service::Outbox: return features_.outbox;
    default: return false;
    }
}
esp_err_t StartupPlan::last_error(Service service) const noexcept {
    return index(service) < service_count ? errors_[index(service)].load() : ESP_ERR_INVALID_ARG;
}
esp_err_t StartupPlan::cleanup_error(Service service) const noexcept {
    return index(service) < service_count ? cleanup_errors_[index(service)].load() : ESP_ERR_INVALID_ARG;
}
std::size_t StartupPlan::node_count() const noexcept {
    std::size_t count = 0;
    for (std::size_t i = 0; i < service_count; ++i)
        if (enabled(static_cast<Service>(i))) count += 3;
    return count;
}

aspect::AspectResult StartupPlan::start(Service service) {
    if (service == Service::Sdk && has_retained_resources()) {
        errors_[index(service)] = ESP_ERR_INVALID_STATE;
        return failure("retained startup resources must be cleaned before restart");
    }
    cleanup_errors_[index(service)] = ESP_OK;
    const auto result = hooks_.start(hooks_.context, service);
    acquired_[index(service)] = true;
    errors_[index(service)] = result;
    if (result == ESP_OK) return aspect::AspectResult::success();
    // Aspect cannot unwind an action that explicitly failed; retire its partial
    // acquisition here, while preserving both the original and cleanup errors.
    (void)stop(service);
    return failure("startup service could not start");
}
bool StartupPlan::settled(Service service) {
    const auto result = hooks_.poll(hooks_.context, service);
    errors_[index(service)] = result;
    return result != ESP_ERR_NOT_FINISHED;
}
aspect::AspectResult StartupPlan::ready(Service service) {
    // A terminal failure ends the interruptible wait, but never opens a ready
    // gate. Check again instead of treating task creation as service readiness.
    const auto result = hooks_.poll(hooks_.context, service);
    errors_[index(service)] = result;
    return result == ESP_OK ? aspect::AspectResult::success("service ready")
                            : failure("startup service failed its readiness check");
}
aspect::AspectResult StartupPlan::stop(Service service) {
    if (!acquired_[index(service)]) return aspect::AspectResult::success();
    for (std::size_t i = 0; i < service_count; ++i) {
        if (acquired_[i] && (prerequisites_[i] & (std::uint32_t{1} << index(service)))) {
            cleanup_errors_[index(service)] = ESP_ERR_INVALID_STATE;
            return failure("startup prerequisite retained while a dependent is still active");
        }
    }
    const auto result = hooks_.stop(hooks_.context, service);
    cleanup_errors_[index(service)] = result;
    if (result == ESP_OK) acquired_[index(service)] = false;
    return result == ESP_OK ? aspect::AspectResult::success() : failure("startup service cleanup failed");
}

bool StartupPlan::has_retained_resources() const noexcept {
    for (const auto& resource : acquired_) if (resource.load()) return true;
    return false;
}
esp_err_t StartupPlan::retry_cleanup() {
    if (!lifecycle_ || (lifecycle_->state() != aspect::AspectState::Failed &&
                        lifecycle_->state() != aspect::AspectState::Stopped)) return ESP_ERR_INVALID_STATE;
    esp_err_t first_error = ESP_OK;
    for (std::size_t i = service_count; i-- > 0;) {
        const auto result = stop(static_cast<Service>(i));
        if (!result && first_error == ESP_OK) first_error = cleanup_errors_[i].load();
    }
    return first_error;
}

aspect::AspectResult StartupPlan::register_graph(aspect::Aspect& lifecycle, Features features, ServiceHooks hooks) {
    if (registered_) return aspect::AspectResult::failure(aspect::AspectStatus::RegistrationClosed, "startup plan already registered");
    if (!hooks.start || !hooks.poll || !hooks.stop || !features.readiness_timeout_ms ||
        (features.profile != Profile::Minimal && features.profile != Profile::Full) ||
        !features.poll_interval_ms || (features.trace_stream && !features.trace_capture) ||
        (features.ui && (features.profile != Profile::Full || !features.display)) ||
        (features.sntp && (!features.wifi || !features.sntp_readiness_timeout_ms)) ||
        (features.wifi && !features.ui && !features.wifi_readiness_timeout_ms) ||
        (features.network_services && !features.wifi) || (features.mqtt && !features.wifi) ||
        ((features.mdns || features.http || features.ota) && !features.wifi) ||
        (features.outbox && (!features.mqtt || !features.storage)))
        return aspect::AspectResult::failure(aspect::AspectStatus::InvalidArgument, "invalid startup plan");
    features_ = features;
    hooks_ = hooks;
    registered_ = true;
    lifecycle_ = &lifecycle;
    for (std::size_t i = 0; i < service_count; ++i) {
        const auto service = static_cast<Service>(i);
        errors_[i] = ESP_ERR_NOT_FINISHED;
        cleanup_errors_[i] = ESP_OK;
        if (!enabled(service)) continue;
        // All init callbacks are deliberately inert: group dependencies gate
        // Aspect's start wave, not its earlier initialization wave.
        auto action = lifecycle.add(names[i].service, [] {})
            .start([this, service] { return start(service); }, [this, service] { return stop(service); });
        const auto dependency = [&](Service prerequisite) {
            if (enabled(prerequisite)) {
                action.depends(ready_name(prerequisite));
                prerequisites_[i] |= std::uint32_t{1} << index(prerequisite);
            }
        };
        if (service != Service::Sdk) dependency(Service::Sdk);
        // Paint the boot screen before starting storage, sensors, models or
        // networking. Headless builds have no display node or dependency.
        if (service != Service::Sdk && service != Service::Display) dependency(Service::Display);
        switch (service) {
        case Service::Storage: dependency(Service::Cron); break;
        case Service::Diagnostics: dependency(Service::Cron); break;
        case Service::AppState: dependency(Service::Settings); break;
        case Service::TraceStream:
            dependency(Service::TraceCapture); dependency(Service::Storage); break;
        case Service::Drivers:
            dependency(Service::Cron); dependency(Service::Storage); break;
        case Service::Trie:
            dependency(Service::Drivers); dependency(Service::Storage); break;
        case Service::Ui: dependency(Service::Trie); dependency(Service::AppState); break;
        case Service::Wifi:
            dependency(Service::Storage);
            dependency(Service::Settings);
            // Keep provisioning responsive: bring up an enabled display before
            // the station connection wait/fallback, as in the P4/QEMU boot path.
            dependency(Service::Ui); break;
        case Service::Sntp:
            dependency(Service::Cron); dependency(Service::Wifi); break;
        case Service::NetworkServices:
            dependency(Service::Wifi); break;
        case Service::Mqtt:
            dependency(Service::Wifi); dependency(Service::Sntp); dependency(Service::Settings); dependency(Service::AppState); break;
        case Service::Http:
            dependency(Service::Wifi); dependency(Service::Storage); dependency(Service::Settings);
            dependency(Service::Diagnostics); dependency(Service::AppState); break;
        case Service::Mdns: dependency(Service::Wifi); dependency(Service::Http); break;
        case Service::Ota: dependency(Service::Wifi); dependency(Service::Sntp); dependency(Service::Settings); break;
        case Service::Outbox: dependency(Service::Mqtt); dependency(Service::Storage); dependency(Service::AppState); break;
        case Service::Application:
            for (std::size_t p = 1; p < index(Service::Application); ++p)
                dependency(static_cast<Service>(p));
            break;
        default: break;
        }
        if (!action) return action.result();
        // Password entry is an interactive wait, not a failing radio startup.
        // The network adapter still enforces its own scan/association/save
        // deadlines. Aspect's explicit zero timeout keeps this group pending
        // until a saved station is usable, while pause/stop remain interruptible.
        const auto timeout = service == Service::Wifi && features_.ui ? 0u :
            service == Service::Application && features_.application_timeout_ms
            ? features_.application_timeout_ms : service == Service::Wifi
            ? features_.wifi_readiness_timeout_ms : service == Service::Sntp
            ? features_.sntp_readiness_timeout_ms : features_.readiness_timeout_ms;
        auto completion = lifecycle.addGroup(names[i].settled).depends(names[i].service)
            .condition([this, service] { return settled(service); }, timeout)
            .conditionPollInterval(features_.poll_interval_ms);
        if (!completion) return completion.result();
        auto gate = lifecycle.add(names[i].ready, [] {}).depends(names[i].settled)
            .start([this, service] { return ready(service); });
        if (!gate) return gate.result();
    }
    return aspect::AspectResult::success("startup graph registered");
}
} // namespace espos::startup

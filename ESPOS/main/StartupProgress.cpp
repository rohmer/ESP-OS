#include "StartupProgress.h"
#include "StartupPlan.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace espos::startup {
namespace {
const char* service_label(const char* name) noexcept {
    if (!name) return "Startup";
    struct Label { Service service; const char* label; };
    constexpr Label labels[] = {
        {Service::Sdk,"System"}, {Service::Display,"Display"},
        {Service::Cron,"Task scheduler"}, {Service::TraceCapture,"Trace recorder"},
        {Service::Storage,"Filesystem"}, {Service::TraceStream,"Trace streaming"},
        {Service::Drivers,"Sensors"}, {Service::Trie,"Prediction model"},
        {Service::Ui,"Application UI"}, {Service::Wifi,"Wi-Fi"},
        {Service::Sntp,"Time synchronization"}, {Service::NetworkServices,"Network services"},
        {Service::Mqtt,"MQTT Agent"},
        {Service::Settings,"Runtime settings"}, {Service::Diagnostics,"Diagnostics"},
        {Service::AppState,"Application state"}, {Service::Http,"Admin API"},
        {Service::Mdns,"Local discovery"}, {Service::Ota,"Update manager"}, {Service::Outbox,"MQTT outbox"},
        {Service::Application,"Application"}
    };
    const std::string_view node(name);
    for (const auto& item : labels) {
        const std::string_view service(StartupPlan::name(item.service));
        if (node == service || (node.starts_with(service) &&
            (node.substr(service.size()) == ".ready" || node.substr(service.size()) == ".settled")))
            return item.label;
    }
    return name;
}
}

void StartupProgress::set(unsigned percent, bool failed, const char* text) noexcept {
    std::array<char, 160> copy{};
    std::snprintf(copy.data(), copy.size(), "%s", text ? text : "Starting ESP-OS...");
    percent = std::min(100u, percent);
    if (percent == progress_.percent && failed == progress_.failed && copy == progress_.text) return;
    progress_.percent = percent;
    progress_.failed = failed;
    progress_.text = copy;
    ++progress_.revision;
}
void StartupProgress::reset(std::size_t nodes) noexcept {
    total_ = std::min(nodes, aspect::MaxNodes);
    set(0, false, "Preparing startup...");
}
void StartupProgress::observe(const aspect::AspectChange& change, std::size_t ready_count) noexcept {
    const auto completed = std::min(ready_count, total_);
    const auto percent = std::max(progress_.percent,
        total_ ? static_cast<unsigned>(completed * 99 / total_) : 0u);
    if (change.hasError && (change.isBooting || change.isStarting)) {
        std::array<char, 160> text{};
        std::snprintf(text.data(), text.size(), "%s failed: %s", service_label(change.nodeName),
            change.result.message ? change.result.message : "Startup error");
        set(percent, true, text.data());
        return;
    }
    // Preserve the useful error during rollback. A later forward-start event
    // can mean Aspect accepted an optional failure and continued normally.
    if (progress_.failed && !change.isStarting) return;
    if (change.isPaused) { set(percent, false, "Startup paused"); return; }
    if (!change.isStarting || !change.nodeName) {
        set(percent, false, progress_.text.data());
        return;
    }
    std::array<char, 160> text{};
    const std::string_view node(change.nodeName);
    const char* action = node.ends_with(".settled") ? "Waiting for" :
        node.ends_with(".ready") ? "Checking" : "Starting";
    if (change.message && (!std::strcmp(change.message,"service ready") ||
        !std::strcmp(change.message,"step ready") || !std::strcmp(change.message,"group ready")))
        action = "Ready:";
    std::snprintf(text.data(), text.size(), "%s %s", action, service_label(change.nodeName));
    set(percent, false, text.data());
}
void StartupProgress::fail(const char* message) noexcept {
    if (!progress_.failed) set(progress_.percent, true, message ? message : "Startup failed");
}
void StartupProgress::complete() noexcept {
    // Optional node failures can be accepted by Aspect. Overall readiness is
    // authoritative and clears an earlier provisional failure presentation.
    set(100, false, "Startup complete");
}
} // namespace espos::startup

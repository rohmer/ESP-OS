// ESPOS_OPTIONAL_SERVICES v1
#pragma once
#include "StartupPlan.h"
#include "esp_err.h"
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace mqtt {struct Message;}
namespace mqtt_agent {struct Completion;}
namespace espos::mqtt_startup {struct Settings;}
namespace espos::services {
void configure(startup::Features&) noexcept;
esp_err_t start(startup::Service) noexcept;
esp_err_t poll(startup::Service) noexcept;
esp_err_t stop(startup::Service) noexcept;
void applicationReady() noexcept;
void applicationStopping() noexcept;
void mqttMessage(const mqtt::Message&) noexcept;
void mqttCompletion(const mqtt_agent::Completion&) noexcept;
void mqttRetired() noexcept;
// Manager-only, after the previous session is joined; copied runtime strings
// remain stable until that manager's next reload. Malformed persisted settings
// leave the generated configuration intact and report an error in diagnostics.
void mqttConfiguration(mqtt_startup::Settings&) noexcept;
// Default URL comes from Project Creator. No update starts merely by booting.
esp_err_t requestUpdate(std::string_view url={}) noexcept;
// Durable enqueue for application workers; successful return includes fsync.
esp_err_t enqueue(std::string_view topic,const void* bytes,std::size_t length,bool retain=false) noexcept;
}

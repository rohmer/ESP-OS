#pragma once
#include "NetworkServicesConfiguration.h"
#include <map>
namespace espos::creator::detail {
struct ServiceLibrary { const char* key; const char* label; bool Options::*member; bool Options::*automatic; };
inline constexpr std::array<ServiceLibrary, 7> service_libraries{{
    {"ota_manager", "OTA updates", &Options::ota_manager, &Options::ota_auto_start},
    {"runtime_settings", "Runtime settings", &Options::runtime_settings, &Options::settings_auto_start},
    {"diagnostics", "Diagnostics", &Options::diagnostics, &Options::diagnostics_auto_start},
    {"app_state", "Application state", &Options::app_state, &Options::state_auto_start},
    {"mdns_service", "mDNS discovery", &Options::mdns_service, &Options::mdns_auto_start},
    {"http_service", "HTTP / HTTPS", &Options::http_service, &Options::http_auto_start},
    {"mqtt_outbox", "Persistent MQTT outbox", &Options::mqtt_outbox, &Options::outbox_auto_start}}};
struct ServiceBool { const char* key; const char* section; const char* yaml; const char* label; bool Options::*member; };
inline constexpr std::array<ServiceBool, 12> service_booleans{{
    {"ota_auto_start","ota_manager","enabled","Start idle update worker",&Options::ota_auto_start},
    {"ota_require_signed","ota_manager","require_signed","Require signed firmware",&Options::ota_require_signed},
    {"ota_auto_reboot","ota_manager","auto_reboot","Reboot after successful update",&Options::ota_auto_reboot},
    {"settings_auto_start","runtime_settings","enabled","Open settings at startup",&Options::settings_auto_start},
    {"settings_require_encryption","runtime_settings","require_encryption","Require encrypted NVS partition",&Options::settings_require_encryption},
    {"diagnostics_auto_start","diagnostics","enabled","Collect diagnostics at startup",&Options::diagnostics_auto_start},
    {"diagnostics_core_dump","diagnostics","core_dump","Enable flash core dumps",&Options::diagnostics_core_dump},
    {"state_auto_start","app_state","enabled","Start state dispatcher",&Options::state_auto_start},
    {"mdns_auto_start","mdns_service","enabled","Advertise after Wi-Fi has an IP address",&Options::mdns_auto_start},
    {"http_auto_start","http_service","enabled","Start authenticated server",&Options::http_auto_start},
    {"http_tls","http_service","tls","Serve HTTPS",&Options::http_tls},
    {"outbox_auto_start","mqtt_outbox","enabled","Drain outbox automatically",&Options::outbox_auto_start}}};
struct ServiceText { const char* key; const char* section; const char* yaml; const char* label; std::string Options::*member; };
inline constexpr std::array<ServiceText, 6> service_texts{{
    {"ota_url","ota_manager","url","Default HTTPS update URL (manual request)",&Options::ota_url},
    {"settings_partition","runtime_settings","partition","NVS partition label",&Options::settings_partition},
    {"settings_namespace","runtime_settings","namespace","NVS namespace",&Options::settings_namespace},
    {"mdns_hostname","mdns_service","hostname","Local hostname (without .local)",&Options::mdns_hostname},
    {"mdns_instance","mdns_service","instance","Discovery instance name",&Options::mdns_instance},
    {"outbox_directory","mqtt_outbox","directory","Journal directory on mounted filesystem",&Options::outbox_directory}}};
struct ServiceNumber { const char* key; const char* section; const char* yaml; const char* label; unsigned Options::*member; unsigned minimum, maximum; };
inline constexpr std::array<ServiceNumber, 9> service_numbers{{
    {"ota_flash_capacity_mib","ota_manager","flash_capacity_mib","Actual flash size (MiB; 0 uses 4 generic / 16 CrowPanel)",&Options::ota_flash_capacity_mib,0,128},
    {"ota_slot_size_kib","ota_manager","slot_size_kib","Each OTA slot size (KiB; 0 fits available space)",&Options::ota_slot_size_kib,0,65536},
    {"diagnostics_interval_ms","diagnostics","interval_ms","Metrics interval (ms)",&Options::diagnostics_interval_ms,100,3600000},
    {"diagnostics_watchdog_timeout_ms","diagnostics","watchdog_timeout_ms","Watchdog timeout (ms; 0 leaves application control)",&Options::diagnostics_watchdog_timeout_ms,0,60000},
    {"state_queue_capacity","app_state","queue_capacity","Event queue capacity",&Options::state_queue_capacity,1,128},
    {"http_port","http_service","port","Server port",&Options::http_port,1,65535},
    {"outbox_max_bytes","mqtt_outbox","max_bytes","Maximum journal bytes",&Options::outbox_max_bytes,4096,16777216},
    {"outbox_max_records","mqtt_outbox","max_records","Maximum queued records",&Options::outbox_max_records,1,4096},
    {"outbox_retry_ms","mqtt_outbox","retry_ms","Drain retry interval (ms)",&Options::outbox_retry_ms,100,3600000}}};
inline constexpr const char* ota_ca_path = "config/ota-ca.pem";
inline constexpr const char* http_certificate_path = "config/http-server-cert.pem";
inline constexpr const char* http_key_path = ".espos/secrets/http-key.pem";
inline constexpr const char* http_token_path = ".espos/secrets/http-token.txt";
bool service_enabled(const Options& o, const char* key);
bool any_service_library(const Options& o);
bool managed_services(const Options& o);
bool services_need_wifi(const Options& o);
bool services_need_time(const Options& o);
bool read_service_setting(Options& o, const std::string& key, const std::string& value);
bool same_service_configuration(const Options& a, const Options& b);
std::string service_yaml(const Options& o);
std::string service_metadata(const Options& o);
std::string service_settings(const Options& o);
std::string service_sdkconfig(const Options& o);
std::string ota_partition_table(const Options& o);
std::string read_service_asset(const fs::path& path, bool private_key = false, bool token = false);
bool has_http_private_file(const Options& o, bool key);
std::string service_ignore_rules(std::string contents);
}

#pragma once
#include "NetworkServicesConfiguration.h"
namespace espos::creator::detail {
inline constexpr const char* mqtt_secret_path = ".espos/secrets/mqtt-password.txt";
inline constexpr const char* mqtt_ca_path = "config/mqtt-ca.pem";
inline constexpr std::array<NetworkBoolean, 4> mqtt_booleans{{
    {"mqtt_auto_start", &Options::mqtt_auto_start}, {"mqtt_tls", &Options::mqtt_tls},
    {"mqtt_sync_time", &Options::mqtt_sync_time},
    {"mqtt_allow_plaintext_credentials", &Options::mqtt_allow_plaintext_credentials}}};
inline constexpr std::array<NetworkText, 4> mqtt_texts{{
    {"mqtt_broker", &Options::mqtt_broker}, {"mqtt_client_id", &Options::mqtt_client_id},
    {"mqtt_username", &Options::mqtt_username}, {"mqtt_tls_server_name", &Options::mqtt_tls_server_name}}};
inline constexpr std::array<NetworkNumber, 5> mqtt_numbers{{
    {"mqtt_port", &Options::mqtt_port, 1, 65535}, {"mqtt_keepalive_seconds", &Options::mqtt_keepalive_seconds, 1, 65535},
    {"mqtt_connect_timeout_ms", &Options::mqtt_connect_timeout_ms, 1, 120000},
    {"mqtt_retry_seconds", &Options::mqtt_retry_seconds, 1, 3600}, {"mqtt_poll_interval_ms", &Options::mqtt_poll_interval_ms, 1, 1000}}};
bool managed_mqtt(const Options& options);
bool mqtt_sync_required(const Options& options);
bool read_mqtt_setting(Options& options, const std::string& key, const std::string& value);
std::string mqtt_yaml(const Options& options);
std::string mqtt_metadata(const Options& options);
std::string mqtt_settings(const Options& options);
bool same_mqtt_configuration(const Options& left, const Options& right);
bool valid_mqtt_password(const std::string& password);
std::string read_mqtt_password_file(const fs::path& path);
std::string read_mqtt_ca_certificate(const fs::path& path);
bool has_project_mqtt_password(const Options& options);
std::string mqtt_ca_reference(const Options& options);
std::string mqtt_ignore_rules(const std::string& contents);
}

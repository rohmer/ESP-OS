#pragma once
#include "ProjectGenerator.h"
#include <array>
namespace espos::creator::detail {
struct NetworkBoolean { const char* key; bool Options::*member; };
struct NetworkText { const char* key; std::string Options::*member; };
struct NetworkNumber { const char* key; unsigned Options::*member; unsigned minimum, maximum; };
inline constexpr std::array<NetworkBoolean, 3> network_booleans{{
    {"ddns_auto_start", &Options::ddns_auto_start}, {"upnp_auto_start", &Options::upnp_auto_start},
    {"ddns_allow_unsigned_updates", &Options::ddns_allow_unsigned_updates}}};
inline constexpr std::array<NetworkText, 5> network_texts{{
    {"ddns_server", &Options::ddns_server}, {"ddns_zone", &Options::ddns_zone},
    {"ddns_hostname", &Options::ddns_hostname}, {"ddns_protocol", &Options::ddns_protocol},
    {"upnp_device_name", &Options::upnp_device_name}}};
inline constexpr std::array<NetworkNumber, 6> network_numbers{{
    {"ddns_port", &Options::ddns_port, 1, 65535},
    {"ddns_ttl_seconds", &Options::ddns_ttl_seconds, 0, 2147483647},
    {"ddns_refresh_seconds", &Options::ddns_refresh_seconds, 30, 86400},
    {"ddns_timeout_ms", &Options::ddns_timeout_ms, 1, 120000},
    {"upnp_http_port", &Options::upnp_http_port, 1, 65535},
    {"upnp_max_age_seconds", &Options::upnp_max_age_seconds, 1800, 86400}}};
bool managed_ddns(const Options& options);
bool managed_upnp(const Options& options);
bool managed_network_services(const Options& options);
bool valid_network_address(const std::string& value);
bool valid_network_hostname(const std::string& value);
bool read_network_setting(Options& options, const std::string& key, const std::string& value);
bool same_network_services(const Options& left, const Options& right);
std::string network_services_yaml(const Options& options);
std::string network_services_metadata(const Options& options);
std::string network_services_settings(const Options& options);
}

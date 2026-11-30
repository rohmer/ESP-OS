#include "NetworkServicesConfiguration.h"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <iomanip>
#include <sstream>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif
namespace espos::creator {
namespace {
std::string quote(const std::string& value) { std::ostringstream out; out << std::quoted(value); return out.str(); }
std::string canonical_name(std::string value) {
    if (!value.empty() && value.back() == '.') value.pop_back();
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return value;
}
bool dns_name(const std::string& value) {
    const auto name = canonical_name(value);
    if (name.empty() || name.size() > 253) return false;
    std::size_t begin = 0;
    while (begin < name.size()) {
        const auto dot = name.find('.', begin); const auto end = dot == std::string::npos ? name.size() : dot;
        if (end == begin || end - begin > 63 || name[begin] == '-' || name[end - 1] == '-') return false;
        for (auto i = begin; i < end; ++i)
            if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '-')) return false;
        begin = end + 1;
    }
    return name.back() != '.';
}
bool server_address(const std::string& value) {
    unsigned char bytes[16]{};
    if (inet_pton(AF_INET, value.c_str(), bytes) == 1)
        return bytes[0] != 0 && bytes[0] < 224;
    if (inet_pton(AF_INET6, value.c_str(), bytes) != 1) return false;
    const bool unspecified = std::all_of(std::begin(bytes), std::end(bytes), [](auto byte) { return byte == 0; });
    if (unspecified || bytes[0] == 0xff || (bytes[0] == 0xfe && (bytes[1] & 0xc0) == 0x80)) return false;
    // Mapped IPv4 has the same unicast restrictions as its dotted spelling.
    const bool mapped = std::all_of(bytes, bytes + 10, [](auto byte) { return byte == 0; }) && bytes[10] == 255 && bytes[11] == 255;
    return !mapped || (bytes[12] != 0 && bytes[12] < 224);
}
bool device_name(const std::string& value) {
    if (value.empty() || value.size() > 128 || std::isspace(static_cast<unsigned char>(value.front())) ||
        std::isspace(static_cast<unsigned char>(value.back()))) return false;
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<unsigned char>(value[i++]); unsigned scalar = first, count = 0, minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) { scalar = first & 31; count = 1; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { scalar = first & 15; count = 2; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { scalar = first & 7; count = 3; minimum = 0x10000; }
        else if (first >= 0x80) return false;
        for (unsigned n = 0; n < count; ++n) {
            if (i == value.size()) return false;
            const auto next = static_cast<unsigned char>(value[i++]); if ((next & 0xc0) != 0x80) return false;
            scalar = (scalar << 6) | (next & 63);
        }
        if (scalar < minimum || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff) ||
            scalar < 0x20 || (scalar >= 0x7f && scalar <= 0x9f) || scalar == 0xfffe || scalar == 0xffff) return false;
    }
    return true;
}
}
namespace detail {
bool valid_network_address(const std::string& value) { return server_address(value); }
bool valid_network_hostname(const std::string& value) { return dns_name(value); }
bool managed_ddns(const Options& o) { return o.ddns && o.ddns_auto_start; }
bool managed_upnp(const Options& o) { return o.upnp && o.upnp_auto_start; }
bool managed_network_services(const Options& o) { return managed_ddns(o) || managed_upnp(o); }
bool read_network_setting(Options& o, const std::string& key, const std::string& value) {
    for (const auto& f : network_booleans) if (key == f.key) { if (value == "0" || value == "1") o.*f.member = value == "1"; return true; }
    for (const auto& f : network_texts) if (key == f.key) { o.*f.member = value; return true; }
    for (const auto& f : network_numbers) if (key == f.key) {
        unsigned number = 0; const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
        if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && number >= f.minimum && number <= f.maximum) o.*f.member = number;
        return true;
    }
    return false;
}
bool same_network_services(const Options& a, const Options& b) {
    if (a.ddns != b.ddns || a.upnp != b.upnp) return false;
    for (const auto& f : network_booleans) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : network_texts) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : network_numbers) if (a.*f.member != b.*f.member) return false;
    return true;
}
std::string network_services_yaml(const Options& o) {
    return "\nddns:\n  enabled: " + std::string(managed_ddns(o) ? "true" : "false") +
        "\n  server: " + quote(o.ddns_server) + "\n  port: " + std::to_string(o.ddns_port) +
        "\n  zone: " + quote(o.ddns_zone) + "\n  hostname: " + quote(o.ddns_hostname) +
        "\n  ttl_seconds: " + std::to_string(o.ddns_ttl_seconds) + "\n  refresh_seconds: " + std::to_string(o.ddns_refresh_seconds) +
        "\n  timeout_ms: " + std::to_string(o.ddns_timeout_ms) + "\n  protocol: " + o.ddns_protocol +
        "\n  allow_unsigned_updates: " + (o.ddns_allow_unsigned_updates ? "true" : "false") +
        "\n\nupnp:\n  enabled: " + (managed_upnp(o) ? "true" : "false") + "\n  device_name: " + quote(o.upnp_device_name) +
        "\n  http_port: " + std::to_string(o.upnp_http_port) + "\n  max_age_seconds: " + std::to_string(o.upnp_max_age_seconds) + "\n";
}
std::string network_services_metadata(const Options& o) {
    std::string out = ",\n  \"network_services_settings_version\": 1";
    for (const auto& f : network_booleans) out += ",\n  " + quote(f.key) + ": " + (o.*f.member ? "true" : "false");
    for (const auto& f : network_texts) out += ",\n  " + quote(f.key) + ": " + quote(o.*f.member);
    for (const auto& f : network_numbers) out += ",\n  " + quote(f.key) + ": " + std::to_string(o.*f.member);
    return out;
}
std::string network_services_settings(const Options& o) {
    std::string out;
    for (const auto& f : network_booleans) out += std::string(f.key) + " " + quote(o.*f.member ? "1" : "0") + "\n";
    for (const auto& f : network_texts) out += std::string(f.key) + " " + quote(o.*f.member) + "\n";
    for (const auto& f : network_numbers) out += std::string(f.key) + " " + quote(std::to_string(o.*f.member)) + "\n";
    return out;
}
}
std::string validate_network_services_configuration(const Options& o) {
    for (const auto& f : detail::network_numbers) if (o.*f.member < f.minimum || o.*f.member > f.maximum)
        return std::string(f.key) + " must be from " + std::to_string(f.minimum) + " to " + std::to_string(f.maximum) + ".";
    if (!o.ddns_server.empty() && !server_address(o.ddns_server)) return "DDNS server must be a numeric unicast IPv4 or IPv6 address (without a URL, port or scope); link-local IPv6 is not supported.";
    if (!o.ddns_zone.empty() && !dns_name(o.ddns_zone)) return "DDNS zone must be an ASCII DNS name with labels of at most 63 characters.";
    if (!o.ddns_hostname.empty() && !dns_name(o.ddns_hostname)) return "DDNS hostname must be a complete ASCII DNS name.";
    if (!o.ddns_hostname.empty() && !o.ddns_zone.empty()) {
        const auto host = canonical_name(o.ddns_hostname), zone = canonical_name(o.ddns_zone);
        if (host != zone && (host.size() <= zone.size() || host.compare(host.size() - zone.size(), zone.size(), zone) || host[host.size() - zone.size() - 1] != '.'))
            return "DDNS hostname must be within the configured zone.";
    }
    if (o.ddns_protocol != "tcp" && o.ddns_protocol != "udp") return "DDNS protocol must be tcp or udp.";
    if (!device_name(o.upnp_device_name)) return "UPnP device name must be trimmed, valid UTF-8 text of 1 to 128 bytes without control characters.";
    if (detail::managed_ddns(o)) {
        if (o.ddns_server.empty() || o.ddns_zone.empty() || o.ddns_hostname.empty()) return "Automatic DDNS requires a DNS server address, zone and complete hostname.";
        if (!o.ddns_allow_unsigned_updates) return "Automatic DDNS requires explicit acknowledgement of unsigned updates on a trusted LAN.";
    }
    if (detail::managed_network_services(o) && (!o.wifi || !target_info(o.board).wifi))
        return "Automatic DDNS/UPnP needs a Wi-Fi-capable target with Include Wi-Fi selected. Turn off automatic startup for a manual/Ethernet application.";
    return {};
}
}

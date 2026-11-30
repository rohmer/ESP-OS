#include "MqttConfiguration.h"
#include <charconv>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace espos::creator {
namespace {
std::string quote(const std::string& s) { std::ostringstream out; out << std::quoted(s); return out.str(); }
bool utf8(const std::string& value, std::size_t maximum, bool password = false) {
    if (value.size() > maximum) return false;
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<unsigned char>(value[i++]); unsigned cp = first, count = 0, minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) { cp = first & 31; count = 1; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { cp = first & 15; count = 2; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { cp = first & 7; count = 3; minimum = 0x10000; }
        else if (first >= 0x80) return false;
        for (unsigned n = 0; n < count; ++n) {
            if (i == value.size()) return false;
            const auto next = static_cast<unsigned char>(value[i++]); if ((next & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (next & 63);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
        if (password) { if (cp == 0 || cp == '\r' || cp == '\n') return false; }
        else if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || (cp >= 0xfdd0 && cp <= 0xfdef) || (cp & 0xfffe) == 0xfffe) return false;
    }
    return true;
}
bool broker(const std::string& value) {
    if (value.empty() || value.size() > 254 || (value.size() == 254 && value.back() != '.')) return false;
    if (value.find(':') != std::string::npos) return detail::valid_network_address(value);
    bool numeric = true;
    for (const auto c : value) if (!((c >= '0' && c <= '9') || c == '.')) numeric = false;
    return numeric ? detail::valid_network_address(value) : detail::valid_network_hostname(value);
}
std::string bounded_file(const fs::path& path, std::size_t maximum, const char* message) {
    try {
        if (!fs::is_regular_file(path) || fs::file_size(path) > maximum) throw std::runtime_error(message);
        std::ifstream file(path, std::ios::binary); if (!file) throw std::runtime_error(message);
        std::string value(maximum + 1, '\0');
        file.read(value.data(), static_cast<std::streamsize>(value.size()));
        value.resize(static_cast<std::size_t>(file.gcount()));
        if (value.size() > maximum || file.bad()) throw std::runtime_error(message);
        return value;
    } catch (...) { throw std::runtime_error(message); }
}
std::string ca_metadata_path(const Options& o) {
    if (o.mqtt_ca_certificate.empty()) return {};
    if (detail::managed_mqtt(o) && o.mqtt_tls) return detail::mqtt_ca_path;
    return fs::absolute(o.mqtt_ca_certificate).lexically_normal().generic_u8string();
}
}
namespace detail {
bool managed_mqtt(const Options& o) { return o.mqtt_agent && o.mqtt_auto_start; }
bool mqtt_sync_required(const Options& o) { return managed_mqtt(o) && o.mqtt_tls && o.mqtt_sync_time; }
bool valid_mqtt_password(const std::string& value) { return utf8(value, 1024, true); }
std::string read_mqtt_password_file(const fs::path& path) {
    const auto value = bounded_file(path, 1024, "MQTT password file must be readable UTF-8, at most 1024 bytes, without NUL or line breaks.");
    if (!valid_mqtt_password(value)) throw std::runtime_error("MQTT password file must be readable UTF-8, at most 1024 bytes, without NUL or line breaks.");
    return value;
}
std::string read_mqtt_ca_certificate(const fs::path& path) {
    auto value = bounded_file(path, 16384, "MQTT CA certificate must be a readable ASCII PEM file of at most 16384 bytes.");
    for (const auto c : value) if (static_cast<unsigned char>(c) > 127 || c == 0) throw std::runtime_error("MQTT CA certificate must contain ASCII PEM certificates.");
    const auto begin = value.find("-----BEGIN CERTIFICATE-----"), end = value.find("-----END CERTIFICATE-----");
    if (begin == std::string::npos || end == std::string::npos || end <= begin || value.find("PRIVATE KEY") != std::string::npos)
        throw std::runtime_error("MQTT CA certificate must contain PEM CERTIFICATE markers, without private keys.");
    return value;
}
bool has_project_mqtt_password(const Options& o) {
    if (o.mqtt_password_provided) return true;
    if (o.output_parent.empty() || o.project_name.empty()) return false;
    auto path = fs::absolute(o.output_parent / o.project_name).lexically_normal();
    const auto check = [](const fs::path& current) {
        std::error_code error; const auto status = fs::symlink_status(current, error);
        if (!error && fs::is_symlink(status)) throw std::runtime_error("MQTT project-local secret paths must not be links or redirected directories.");
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("MQTT project-local secret paths must not be links or redirected directories.");
#endif
    };
    check(path);
    for (const auto& part : fs::path(mqtt_secret_path)) { path /= part; check(path); }
    std::error_code error;
    return fs::is_regular_file(path, error);
}
std::string mqtt_ca_reference(const Options& o) { return ca_metadata_path(o); }
bool read_mqtt_setting(Options& o, const std::string& key, const std::string& value) {
    for (const auto& f : mqtt_booleans) if (key == f.key) { if (value == "0" || value == "1") o.*f.member = value == "1"; return true; }
    for (const auto& f : mqtt_texts) if (key == f.key) { o.*f.member = value; return true; }
    for (const auto& f : mqtt_numbers) if (key == f.key) {
        unsigned number = 0; const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
        if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && number >= f.minimum && number <= f.maximum) o.*f.member = number;
        return true;
    }
    if (key == "mqtt_ca_certificate") { o.mqtt_ca_certificate = fs::u8path(value); return true; }
    return false;
}
std::string mqtt_yaml(const Options& o) {
    return "\nmqtt:\n  enabled: " + std::string(managed_mqtt(o) ? "true" : "false") +
        "\n  broker: " + quote(o.mqtt_broker) + "\n  port: " + std::to_string(o.mqtt_port) + "\n  client_id: " + quote(o.mqtt_client_id) +
        "\n  username: " + quote(o.mqtt_username) + "\n  password_file: " + quote(has_project_mqtt_password(o) ? mqtt_secret_path : "") +
        "\n  tls: " + (o.mqtt_tls ? "true" : "false") + "\n  sync_time: " + (o.mqtt_sync_time ? "true" : "false") + "\n  ca_certificate: " + quote(ca_metadata_path(o)) +
        "\n  tls_server_name: " + quote(o.mqtt_tls_server_name) + "\n  allow_plaintext_credentials: " + (o.mqtt_allow_plaintext_credentials ? "true" : "false") +
        "\n  keepalive_seconds: " + std::to_string(o.mqtt_keepalive_seconds) + "\n  connect_timeout_ms: " + std::to_string(o.mqtt_connect_timeout_ms) +
        "\n  retry_seconds: " + std::to_string(o.mqtt_retry_seconds) + "\n  poll_interval_ms: " + std::to_string(o.mqtt_poll_interval_ms) + "\n";
}
std::string mqtt_metadata(const Options& o) {
    std::string out = ",\n  \"mqtt_settings_version\": 1";
    for (const auto& f : mqtt_booleans) out += ",\n  " + quote(f.key) + ": " + (o.*f.member ? "true" : "false");
    for (const auto& f : mqtt_texts) out += ",\n  " + quote(f.key) + ": " + quote(o.*f.member);
    for (const auto& f : mqtt_numbers) out += ",\n  " + quote(f.key) + ": " + std::to_string(o.*f.member);
    return out + ",\n  \"mqtt_ca_certificate\": " + quote(ca_metadata_path(o)) +
        ",\n  \"mqtt_password_file\": " + quote(has_project_mqtt_password(o) ? mqtt_secret_path : "");
}
std::string mqtt_settings(const Options& o) {
    std::string out;
    for (const auto& f : mqtt_booleans) out += std::string(f.key) + " " + quote(o.*f.member ? "1" : "0") + "\n";
    for (const auto& f : mqtt_texts) out += std::string(f.key) + " " + quote(o.*f.member) + "\n";
    for (const auto& f : mqtt_numbers) out += std::string(f.key) + " " + quote(std::to_string(o.*f.member)) + "\n";
    return out + "mqtt_ca_certificate " + quote(o.mqtt_ca_certificate.u8string()) + "\n";
}
bool same_mqtt_configuration(const Options& a, const Options& b) {
    for (const auto& f : mqtt_booleans) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : mqtt_texts) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : mqtt_numbers) if (a.*f.member != b.*f.member) return false;
    if (managed_mqtt(a) && a.mqtt_tls) {
        if (read_mqtt_ca_certificate(a.mqtt_ca_certificate) != read_mqtt_ca_certificate(b.mqtt_ca_certificate)) return false;
    } else if (ca_metadata_path(a) != ca_metadata_path(b)) return false;
    return true;
}
std::string mqtt_ignore_rules(const std::string& original) {
    if (original.find("# ESPOS_MQTT_SECRETS v1") != std::string::npos) return original;
    auto result = original; if (!result.empty() && result.back() != '\n') result += '\n';
    return result + "\n# ESPOS_MQTT_SECRETS v1\n/.espos/secrets/\n/.creator/regeneration-backups/\n";
}
}
std::string validate_mqtt_configuration(const Options& o) {
    for (const auto c : o.mqtt_ca_certificate.u8string()) if (static_cast<unsigned char>(c) < 32)
        return "MQTT CA certificate path must not contain control characters.";
    for (const auto& f : detail::mqtt_numbers) if (o.*f.member < f.minimum || o.*f.member > f.maximum)
        return std::string(f.key) + " must be from " + std::to_string(f.minimum) + " to " + std::to_string(f.maximum) + ".";
    if (!o.mqtt_broker.empty() && !broker(o.mqtt_broker)) return "MQTT broker must be an ASCII DNS hostname or unicast IP address, without a URL, port or IPv6 scope.";
    if (!o.mqtt_tls_server_name.empty() && !broker(o.mqtt_tls_server_name)) return "MQTT TLS server name must be an ASCII hostname or IP address.";
    if (!utf8(o.mqtt_client_id, 128) || !utf8(o.mqtt_username, 128)) return "MQTT client ID and username must be valid UTF-8 of at most 128 bytes without controls or noncharacters.";
    if (o.mqtt_password_provided && !detail::valid_mqtt_password(o.mqtt_password)) return "MQTT password must be valid UTF-8 of at most 1024 bytes without NUL or line breaks.";
    if (!detail::managed_mqtt(o)) return {};
    if (o.mqtt_broker.empty()) return "Automatic MQTTAgent requires a broker hostname or IP address.";
    if (!o.wifi || !target_info(o.board).wifi) return "Automatic MQTTAgent requires a Wi-Fi-capable target with Include Wi-Fi selected.";
    std::string password;
    try {
        if (o.mqtt_password_provided) password = o.mqtt_password;
        else if (detail::has_project_mqtt_password(o)) password = detail::read_mqtt_password_file(o.output_parent / o.project_name / detail::mqtt_secret_path);
        if (o.mqtt_tls) detail::read_mqtt_ca_certificate(o.mqtt_ca_certificate);
    } catch (const std::exception& e) { return e.what(); }
    if (!password.empty() && o.mqtt_username.empty()) return "An MQTT password requires a username.";
    if (!o.mqtt_tls && (!o.mqtt_username.empty() || !password.empty()) && !o.mqtt_allow_plaintext_credentials)
        return "Sending MQTT credentials without TLS requires explicit plaintext permission.";
    return {};
}
}

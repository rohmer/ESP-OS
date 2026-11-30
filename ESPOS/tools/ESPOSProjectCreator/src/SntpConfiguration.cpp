#include "SntpConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include <algorithm>
#include <iomanip>
#include <sstream>
namespace espos::creator {
namespace detail {
bool managed_sntp(const Options& options) { return detail::services_need_time(options) || detail::mqtt_sync_required(options) || (options.sntp && (options.sntp_sync_on_startup || options.sntp_daily_sync)); }
bool valid_sntp_server(const std::string& server) {
    if (server.empty() || server.size() > 253) return false;
    const bool numeric = std::all_of(server.begin(), server.end(), [](unsigned char c) { return (c >= '0' && c <= '9') || c == '.'; });
    std::size_t start = 0; unsigned labels = 0;
    const auto length = !numeric && server.back() == '.' ? server.size() - 1 : server.size();
    if (!length || server[length-1] == '.') return false;
    while (start < length) {
        const auto finish = server.find('.', start);
        const auto end = finish == std::string::npos ? length : finish;
        const auto count = end - start;
        if (!count || count > 63 || server[start] == '-' || server[end-1] == '-') return false;
        unsigned octet = 0;
        for (auto i = start; i < end; ++i) {
            const unsigned char c = static_cast<unsigned char>(server[i]);
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
            if (numeric) octet = octet * 10 + unsigned(c - '0');
        }
        if (numeric && (count > 3 || octet > 255 || (count > 1 && server[start] == '0'))) return false;
        ++labels; start = end + 1;
        if (start == length && numeric) return false;
    }
    return !numeric || labels == 4;
}
namespace { std::string quote(const std::string& value) { std::ostringstream result; result << std::quoted(value); return result.str(); } }
std::string sntp_yaml(const Options& options) {
    return "\nsntp:\n  enabled: " + std::string(managed_sntp(options) ? "true" : "false") +
        "\n  server: " + quote(options.sntp_server) + "\n  sync_on_startup: " + ((options.sntp_sync_on_startup || detail::mqtt_sync_required(options) || detail::services_need_time(options)) ? "true" : "false") +
        "\n  daily_sync: " + (options.sntp_daily_sync ? "true" : "false") + "\n  timeout_ms: " + std::to_string(options.sntp_timeout_ms) + "\n";
}
std::string sntp_metadata(const Options& options) {
    return ",\n  \"sntp_settings_version\": 1,\n  \"sntp_server\": " + quote(options.sntp_server) +
        ",\n  \"sntp_sync_on_startup\": " + ((options.sntp_sync_on_startup || detail::mqtt_sync_required(options) || detail::services_need_time(options)) ? "true" : "false") +
        ",\n  \"sntp_daily_sync\": " + (options.sntp_daily_sync ? "true" : "false") +
        ",\n  \"sntp_timeout_ms\": " + std::to_string(options.sntp_timeout_ms);
}
}
std::string validate_sntp_configuration(const Options& options) {
    if (!detail::valid_sntp_server(options.sntp_server)) return "SNTP server must be a hostname or IPv4 address (up to 253 ASCII characters), without a URL or port.";
    if (options.sntp_timeout_ms < 1000 || options.sntp_timeout_ms > 120000) return "SNTP timeout must be from 1000 to 120000 milliseconds.";
    if (detail::managed_sntp(options)) {
        if (!target_info(options.board).wifi) return "Automatic SNTP needs a Wi-Fi-capable target. Clear both automatic sync options for manual/Ethernet use.";
        if (!options.wifi) return "Automatic SNTP needs Include Wi-Fi. Enable Wi-Fi, or clear both automatic sync options for manual/Ethernet use.";
    }
    return {};
}
}

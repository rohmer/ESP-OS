#include "SntpConfiguration.h"
#include <iostream>
#include <stdexcept>
using namespace espos::creator;
namespace { void check(bool value, const char* text) { if (!value) throw std::runtime_error(text); } }
int main() {
    try {
        Options options;
        check(validate_sntp_configuration(options).empty() && !detail::managed_sntp(options), "Default SNTP must be disabled");
        for (const auto* server : {"pool.ntp.org", "TIME.EXAMPLE.", "localhost", "a-b.example", "192.168.1.1", "0.0.0.0", "255.255.255.255"})
            check(detail::valid_sntp_server(server), "Valid SNTP host rejected");
        for (const auto* server : {"", ".", "a..", ".example", "a..b", "-a.example", "a-.example", "a_b", "123", "1.2.3", "1.2.3.4.",
                                  "256.2.3.4", "01.2.3.4", "1.2.3.4:123", "[::1]", "::1", "https://time.example", "a;b", "a b", "a\nb", "\xc3\xa9.example"})
            check(!detail::valid_sntp_server(server), "Invalid SNTP host accepted");
        check(detail::valid_sntp_server(std::string(63,'a') + ".example") && !detail::valid_sntp_server(std::string(64,'a') + ".example"), "SNTP label bound is incorrect");
        check(!detail::valid_sntp_server(std::string(254,'a')), "SNTP host bound is incorrect");
        options.sntp = true;
        check(!validate_sntp_configuration(options).empty(), "Managed SNTP requires Wi-Fi");
        options.wifi = true;
        check(validate_sntp_configuration(options).empty() && detail::managed_sntp(options), "Managed SNTP defaults rejected");
        for (unsigned timeout : {1000u,15000u,120000u}) { options.sntp_timeout_ms = timeout; check(validate_sntp_configuration(options).empty(), "Valid timeout rejected"); }
        for (unsigned timeout : {0u,999u,120001u}) { options.sntp_timeout_ms = timeout; check(!validate_sntp_configuration(options).empty(), "Invalid timeout accepted"); }
        options.sntp_timeout_ms = 15000; options.board = Board::GenericH2; options.wifi = false;
        check(!validate_sntp_configuration(options).empty(), "Automatic SNTP accepted without station support");
        options.sntp_sync_on_startup = false; options.sntp_daily_sync = false;
        check(validate_sntp_configuration(options).empty() && !detail::managed_sntp(options), "Manual/Ethernet SNTP rejected on a non-Wi-Fi processor");
        check(detail::sntp_yaml(options).find("enabled: false") != std::string::npos, "Library-only mode started a managed service");
        std::cout << "SNTP server, timeout and managed/manual dependency validation passed.\n"; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

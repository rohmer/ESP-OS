#include "NetworkServicesConfiguration.h"
#include <iostream>
#include <stdexcept>
using namespace espos::creator;
namespace {
unsigned checks = 0;
void check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
Options automatic() {
    Options o; o.ddns = o.upnp = o.wifi = true;
    o.ddns_server = "192.0.2.53"; o.ddns_zone = "example.test"; o.ddns_hostname = "office.example.test";
    o.ddns_allow_unsigned_updates = true; return o;
}
}
int main() {
    try {
        Options defaults;
        check(defaults.ddns_auto_start && defaults.upnp_auto_start && !defaults.ddns && !defaults.upnp,
              "Newly selected services must default to automatic without being enabled by default");
        check(validate_network_services_configuration(defaults).empty(), "Default disabled configuration invalid");
        auto o = automatic(); check(validate_network_services_configuration(o).empty(), "Valid automatic network services rejected");
        for (const auto& server : {"192.0.2.1", "2001:db8::53", "::1", "::ffff:192.0.2.5"}) {
            o.ddns_server = server; check(validate_network_services_configuration(o).empty(), "Valid numeric server rejected");
        }
        for (const auto& server : {"", "pool.example.test", "https://192.0.2.1", "0.0.0.0", "0.1.2.3", "224.0.0.1", "255.255.255.255", "192.0.2.1:53", "01.2.3.4", "::", "ff02::1", "fe80::1", "fe80::1%3", "::ffff:224.0.0.1", "2001:db8:::3"}) {
            o.ddns_server = server; check(!validate_network_services_configuration(o).empty(), "Unsafe or nonnumeric automatic server accepted");
        }
        o = automatic();
        for (const auto& host : {"example.test", "EXAMPLE.TEST.", "deep.room.example.test.", "123.example.test"}) {
            o.ddns_hostname = host; check(validate_network_services_configuration(o).empty(), "Valid in-zone hostname rejected");
        }
        for (const auto& host : {"elsewhere.test", "badexample.test", "bad..example.test", "-bad.example.test", "bad_.example.test", "bad.example.test..", "bad.example.test/", "\xc3\xa9.example.test"}) {
            o.ddns_hostname = host; check(!validate_network_services_configuration(o).empty(), "Invalid or out-of-zone hostname accepted");
        }
        o = automatic(); o.ddns_allow_unsigned_updates = false;
        check(!validate_network_services_configuration(o).empty(), "Missing trusted-LAN acknowledgement accepted");
        o.ddns_auto_start = o.upnp_auto_start = false; o.wifi = false; o.board = Board::GenericH2;
        check(validate_network_services_configuration(o).empty(), "Caller-started/Ethernet mode required Wi-Fi");
        o.upnp_auto_start = true;
        check(!validate_network_services_configuration(o).empty(), "Automatic UPnP accepted a radio-free target");
        for (const auto& f : detail::network_numbers) {
            o = automatic(); o.*f.member = f.minimum;
            check(validate_network_services_configuration(o).empty(), "Valid numeric lower bound rejected");
            o.*f.member = f.maximum; check(validate_network_services_configuration(o).empty(), "Valid numeric upper bound rejected");
            if (f.minimum) { o.*f.member = f.minimum - 1; check(!validate_network_services_configuration(o).empty(), "Invalid numeric lower bound accepted"); }
            o.*f.member = f.maximum + 1; check(!validate_network_services_configuration(o).empty(), "Invalid numeric upper bound accepted");
        }
        for (const auto& name : {std::string("Kitchen & hall"), std::string("Espa\xc3\xb1ol"), std::string(128, 'x')}) {
            o = automatic(); o.upnp_device_name = name; check(validate_network_services_configuration(o).empty(), "Valid UPnP name rejected");
        }
        for (const auto& name : {std::string{}, std::string(" leading"), std::string("trailing "), std::string(129, 'x'), std::string("bad\nname"), std::string("bad\xc2\x80"), std::string("\xc0\xaf"), std::string("\xed\xa0\x80"), std::string("\xf4\x90\x80\x80")}) {
            o = automatic(); o.upnp_device_name = name; check(!validate_network_services_configuration(o).empty(), "Invalid UPnP name accepted");
        }
        o = automatic();
        const auto yaml = detail::network_services_yaml(o);
        check(yaml.find("ddns:\n  enabled: true") != std::string::npos && yaml.find("upnp:\n  enabled: true") != std::string::npos, "Auto-enabled YAML missing");
        auto restored = Options{};
        for (const auto& f : detail::network_booleans) detail::read_network_setting(restored, f.key, o.*f.member ? "1" : "0");
        for (const auto& f : detail::network_texts) detail::read_network_setting(restored, f.key, o.*f.member);
        for (const auto& f : detail::network_numbers) detail::read_network_setting(restored, f.key, std::to_string(o.*f.member));
        restored.ddns = restored.upnp = true;
        check(detail::same_network_services(restored, o), "Network field table roundtrip failed");
        std::cout << checks << " network configuration checks passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

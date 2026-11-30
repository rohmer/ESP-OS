#include "MqttConfiguration.h"
#include "SntpConfiguration.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace espos::creator;
namespace {
unsigned checks = 0;
void check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-mqtt-config-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path ca = root / "ca.pem";
    Fixture() { fs::create_directory(root); std::ofstream(ca, std::ios::binary) << "-----BEGIN CERTIFICATE-----\nAA==\n-----END CERTIFICATE-----\n"; }
    ~Fixture() { std::error_code e; if (fs::weakly_canonical(root).parent_path() == parent && root.filename().u8string().rfind(".espos-mqtt-config-",0)==0) fs::remove_all(root,e); }
    Options automatic() const { Options o; o.mqtt_agent = o.wifi = true; o.mqtt_broker = "broker.example.test"; o.mqtt_ca_certificate = ca; return o; }
};
}
int main() {
    try {
        Fixture f; Options defaults;
        check(!defaults.mqtt && !defaults.mqtt_agent && defaults.mqtt_auto_start && defaults.mqtt_tls && defaults.mqtt_sync_time && defaults.mqtt_port == 8883,
              "Fresh MQTT defaults must be disabled, automatic when selected, and verified TLS");
        check(validate_mqtt_configuration(defaults).empty(), "Disabled default MQTT must not require files or networking");
        auto o = f.automatic(); check(validate_mqtt_configuration(o).empty(), "Valid TLS setup rejected");
        for (const auto& name : {"mqtt.example.test", "MQTT.EXAMPLE.TEST.", "192.0.2.2", "2001:db8::2", "::1"}) {
            o.mqtt_broker = name; check(validate_mqtt_configuration(o).empty(), "Valid broker rejected");
        }
        const auto longest = std::string(63,'a')+'.'+std::string(63,'b')+'.'+std::string(63,'c')+'.'+std::string(61,'d')+'.';
        o.mqtt_broker = longest; check(validate_mqtt_configuration(o).empty(), "253-byte name plus optional terminal dot rejected");
        for (const auto& name : {"", "mqtt://broker.test", "broker:8883", "bad..name", "_broker.test", "-bad.test", "0.0.0.0", "224.0.0.1", "::", "ff02::1", "fe80::1", "fe80::1%3", "::ffff:224.0.0.1"}) {
            o.mqtt_broker = name; check(!validate_mqtt_configuration(o).empty(), "Invalid broker accepted");
        }
        for (const auto& field : detail::mqtt_numbers) {
            o=f.automatic(); o.*field.member=field.minimum; check(validate_mqtt_configuration(o).empty(), "Numeric minimum rejected");
            o.*field.member=field.maximum; check(validate_mqtt_configuration(o).empty(), "Numeric maximum rejected");
            o.*field.member=field.minimum-1; check(!validate_mqtt_configuration(o).empty(), "Numeric below-minimum accepted");
            o.*field.member=field.maximum+1; check(!validate_mqtt_configuration(o).empty(), "Numeric above-maximum accepted");
        }
        for (const auto& text : {std::string("Device \xc3\xa9"), std::string(128,'x'), std::string{}}) {
            o=f.automatic(); o.mqtt_username=text; o.mqtt_client_id=text; check(validate_mqtt_configuration(o).empty(), "Valid ID/username rejected");
        }
        for (const auto& text : {std::string(129,'x'), std::string("bad\nname"), std::string("bad\xc2\x80"), std::string("\xc0\xaf"), std::string("\xef\xb7\x90"), std::string("\xf0\x9f\xbf\xbe")}) {
            o=f.automatic(); o.mqtt_username=text; check(!validate_mqtt_configuration(o).empty(), "Invalid ID/username accepted");
        }
        o=f.automatic(); o.mqtt_password_provided=true; o.mqtt_password="sensitive-test-value";
        check(!validate_mqtt_configuration(o).empty(), "Password without username accepted");
        o.mqtt_username="device"; check(validate_mqtt_configuration(o).empty(), "TLS credentials rejected");
        for (const auto& password : {std::string(1025,'x'), std::string("line\n"), std::string("line\r"), std::string("a\0b",3), std::string("\xc0\xaf")}) {
            o.mqtt_password=password; const auto error=validate_mqtt_configuration(o);
            check(!error.empty() && error.find(password)==std::string::npos, "Invalid password accepted or echoed in diagnostic");
        }
        o.mqtt_password="valid\tUTF8-\xc3\xa9"; check(validate_mqtt_configuration(o).empty(), "Valid raw UTF8 password rejected");
        o.mqtt_tls=false; check(!validate_mqtt_configuration(o).empty(), "Plaintext credentials accepted without permission");
        o.mqtt_allow_plaintext_credentials=true; check(validate_mqtt_configuration(o).empty(), "Explicit plaintext permission ignored");
        o.mqtt_auto_start=false; o.wifi=false; o.mqtt_ca_certificate=f.root/"missing.pem"; o.board=Board::GenericH2;
        check(validate_mqtt_configuration(o).empty(), "Caller-started setup read inactive paths or required Wi-Fi");
        o=f.automatic(); o.mqtt_ca_certificate=f.root/"missing.pem";
        check(!validate_mqtt_configuration(o).empty(), "TLS accepted missing CA");
        o=f.automatic(); o.mqtt_sync_time=true; o.sntp=false; o.sntp_sync_on_startup=false; o.sntp_server="time.custom.test";
        check(detail::managed_sntp(o) && detail::sntp_yaml(o).find("sync_on_startup: true")!=std::string::npos &&
              detail::sntp_yaml(o).find("time.custom.test")!=std::string::npos, "TLS clock dependency failed or replaced configured time server");
        o.mqtt_sync_time=false; check(!detail::managed_sntp(o), "Explicit external clock mode still forced SNTP");
        o=f.automatic(); o.mqtt_password="never-in-metadata"; o.mqtt_password_provided=true;
        for (const auto& value : {detail::mqtt_yaml(o), detail::mqtt_metadata(o), detail::mqtt_settings(o)})
            check(value.find(o.mqtt_password)==std::string::npos, "Password entered nonsecret serialization");
        std::cout << checks << " MQTT configuration, redaction and dependency checks passed\n"; return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

"""Automatic network services and ESP-OS MQTT configuration contracts."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import espos_config as config


class NetworkServicesConfigurationTests(unittest.TestCase):
    def base(self, wifi=False):
        return {"espos": {"name": "network-node", "profile": "minimal"}, "wifi": {"enabled": wifi}}

    def dns(self):
        return {"enabled": True, "server": "192.0.2.53", "zone": "devices.example.test",
                "hostname": "panel.devices.example.test", "allow_unsigned_updates": True}

    def test_defaults_and_legacy_library_only_do_not_start_services(self):
        for libraries in ({}, {"ddns": True}, {"upnp": True}, {"ddns": True, "upnp": True}):
            doc = self.base(); doc["libraries"] = libraries
            value = config.validate(doc)
            self.assertFalse(value.ddns_settings.enabled or value.upnp_settings.enabled or value.wifi_enabled)
            self.assertEqual(value.ddns, libraries.get("ddns", False))
            self.assertEqual(value.upnp, libraries.get("upnp", False))
            self.assertIn("set(ESPOS_CONFIGURED_NETWORK_SERVICES OFF)", config.cmake_source(value))

    def test_automatic_service_adds_library_and_requires_wifi_target(self):
        for service, settings in (("ddns", self.dns()), ("upnp", {"enabled": True})):
            doc = self.base(True); doc[service] = settings
            for target in config.SNTP_WIFI_TARGETS:
                with self.subTest(service=service, target=target):
                    value = config.validate(doc, target)
                    self.assertTrue(getattr(value, service))
                    self.assertIn("set(ESPOS_CONFIGURED_NETWORK_SERVICES ON)", config.cmake_source(value))
            for target in ("esp32h2", "esp32h21", "esp32h4", "unknown"):
                with self.assertRaisesRegex(config.ConfigError, "Wi-Fi-capable"):
                    config.validate(doc, target)
            doc["wifi"]["enabled"] = False
            with self.assertRaisesRegex(config.ConfigError, "wifi.enabled"):
                config.validate(doc)

    def test_dns_requires_ack_and_owned_hostname(self):
        dns = self.dns()
        for field in ("server", "zone", "hostname"):
            modified = deepcopy(dns); modified[field] = ""
            with self.subTest(field=field), self.assertRaises(config.ConfigError):
                config.ddns_settings(modified)
        dns["allow_unsigned_updates"] = False
        with self.assertRaisesRegex(config.ConfigError, "allow_unsigned_updates"):
            config.ddns_settings(dns)
        dns = self.dns()
        for host in ("evil-example.test", "device.other.test", "devices.example.test.attacker"):
            dns["hostname"] = host
            with self.assertRaisesRegex(config.ConfigError, "inside"):
                config.ddns_settings(dns)
        for host in ("DEVICES.EXAMPLE.TEST.", "PANEL.devices.example.test", "a.b.devices.example.test."):
            dns["hostname"] = host
            self.assertEqual(config.ddns_settings(dns).hostname, host)
        longest = ".".join(("a"*63, "b"*63, "c"*63, "d"*61)) + "."
        self.assertEqual(len(longest), 254)
        dns["zone"] = dns["hostname"] = longest
        self.assertEqual(config.ddns_settings(dns).hostname, longest)

    def test_numeric_dns_servers_reject_urls_scopes_and_nonunicast(self):
        for server in ("192.0.2.53", "127.0.0.1", "10.0.2.2", "2001:db8::53", "::1"):
            dns = self.dns(); dns["server"] = server
            self.assertEqual(config.ddns_settings(dns).server, server)
        for server in (None, True, 12, "dns.example.test", "http://192.0.2.53", "192.0.2.53:53",
                       "192.0.2.53\n", "01.2.3.4", "0.1.2.3", "0.0.0.0", "224.0.0.1", "255.255.255.255",
                       "::", "ff02::1", "fe80::53", "fe80::53%1", "::ffff:224.0.0.1", "::ffff:0.1.2.3"):
            dns = self.dns(); dns["server"] = server
            with self.subTest(server=server), self.assertRaises(config.ConfigError):
                config.ddns_settings(dns)

    def test_strict_flags_types_ranges_and_domain_escaping(self):
        for value in (None, [], {"extra": True}, {"enabled": 1}, {"allow_unsigned_updates": "true"},
                      {"protocol": "TLS"}, {"port": True}, {"port": 0}, {"port": 65536},
                      {"ttl_seconds": -1}, {"ttl_seconds": 2147483648}, {"refresh_seconds": 29},
                      {"refresh_seconds": 86401}, {"timeout_ms": 0}, {"timeout_ms": 120001},
                      {"zone": "foo..test"}, {"hostname": "x\"\n#error bad"}, {"zone": "é.test"},
                      {"hostname": "x"*64 + ".test"}):
            with self.subTest(value=value), self.assertRaises(config.ConfigError):
                config.ddns_settings(value)
        self.assertEqual(config.ddns_settings({"ttl_seconds": 0}).ttl_seconds, 0)

    def test_upnp_utf8_limits_and_parameter_validation(self):
        for name in ("ESP-OS", "Kitchen panel", "Pantalla áé", "Αθήνα", "é"*64, 'A & B <Panel> "Desk"'):
            self.assertEqual(config.upnp_settings({"device_name": name}).device_name, name)
        for value in (None, [], {"enabled": 1}, {"device_name": ""}, {"device_name": "  "},
                      {"device_name": "x\nname"}, {"device_name": " Panel"}, {"device_name": "Panel "},
                      {"device_name": "x\x7f"}, {"device_name": "\ud800"},
                      {"device_name": "é"*65}, {"device_name": "x\ufffe"}, {"http_port": 0},
                      {"http_port": 65536}, {"max_age_seconds": True}, {"max_age_seconds": 1799},
                      {"max_age_seconds": 86401}):
            with self.subTest(value=repr(value)), self.assertRaises(config.ConfigError):
                config.upnp_settings(value)

    def test_generation_changes_both_macros_and_startup_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for enabled in (True, False, True):
                doc = self.base(enabled)
                doc["ddns"] = {**self.dns(), "enabled": enabled, "protocol": "udp"}
                doc["upnp"] = {"enabled": enabled, "device_name": 'Kitchen "á" panel'}
                value = config.validate(doc)
                config.generate(value, output)
                header = (output/"espos_network_services_config.h").read_text()
                self.assertIn(f"#define ESPOS_DDNS_ENABLED {int(enabled)}", header)
                self.assertIn(f"#define ESPOS_UPNP_ENABLED {int(enabled)}", header)
                self.assertIn('#define ESPOS_DDNS_SERVER "192.0.2.53"', header)
                self.assertIn('#define ESPOS_DDNS_ZONE "devices.example.test"', header)
                self.assertIn('#define ESPOS_DDNS_HOSTNAME "panel.devices.example.test"', header)
                self.assertIn("#define ESPOS_DDNS_PROTOCOL 0", header)
                self.assertIn("#define ESPOS_DDNS_ALLOW_UNSIGNED_UPDATES true", header)
                self.assertIn(config.cpp_literal('Kitchen "á" panel'), header)
                self.assertIn(f"set(ESPOS_CONFIGURED_NETWORK_SERVICES {'ON' if enabled else 'OFF'})",
                              (output/"espos_components.cmake").read_text())

    def test_mqtt_agent_resolves_own_libraries_without_enabling_old_group(self):
        doc = self.base(); doc["libraries"] = {"mqtt_agent": True, "mqtt": False, "grasp": False, "task_scheduler": False}
        value = config.validate(doc)
        self.assertTrue(value.mqtt_agent and value.mqtt and value.grasp and value.task_scheduler)
        self.assertFalse(value.core_mqtt or value.core_mqtt_agent or value.wifi_enabled)
        for key in ("MQTT", "MQTT_AGENT", "GRASP", "TASK_SCHEDULER"):
            self.assertIn(f"set(ESPOS_USE_{key} ON)", config.cmake_source(value))
        doc["libraries"] = {"core_mqtt_agent": True}
        legacy = config.validate(doc)
        self.assertTrue(legacy.core_mqtt_agent and legacy.core_mqtt)
        self.assertFalse(legacy.mqtt or legacy.mqtt_agent)


if __name__ == "__main__":
    unittest.main()

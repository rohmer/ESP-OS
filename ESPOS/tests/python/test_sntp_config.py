"""Native SNTP configuration, strict endpoints, and generated startup selection."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import espos_config as config


class SntpConfigurationTests(unittest.TestCase):
    def base(self):
        return {"espos": {"name": "clock-node", "profile": "minimal"}, "wifi": {"enabled": False}}

    def test_disabled_defaults_do_not_add_library_or_network(self):
        value = config.validate(self.base())
        self.assertFalse(value.sntp)
        self.assertFalse(value.sntp_settings.enabled)
        self.assertEqual(value.sntp_settings.server, "pool.ntp.org")
        self.assertEqual(value.sntp_settings.timeout_ms, 15000)
        self.assertIn("set(ESPOS_USE_SNTP OFF)", config.cmake_source(value))
        self.assertIn("set(ESPOS_CONFIGURED_SNTP OFF)", config.cmake_source(value))

    def test_library_only_enables_worker_dependencies_without_wifi_or_autostart(self):
        for target in ("esp32s3", "esp32p4", "esp32h2", "esp32h21", "esp32h4"):
            doc = self.base()
            doc["libraries"] = {"sntp": True, "task_scheduler": False, "grasp": False}
            value = config.validate(doc, target)
            self.assertTrue(value.sntp and value.task_scheduler and value.grasp)
            self.assertFalse(value.wifi_enabled or value.sntp_settings.enabled or value.core_sntp)
            self.assertIn("set(ESPOS_CONFIGURED_SNTP OFF)", config.cmake_source(value))

    def test_managed_selection_implies_library_and_requires_station_support(self):
        for target in config.SNTP_WIFI_TARGETS:
            doc = self.base(); doc["wifi"]["enabled"] = True
            doc["sntp"] = {"enabled": True}
            value = config.validate(doc, target)
            self.assertTrue(value.sntp and value.task_scheduler and value.grasp)
            self.assertIn("set(ESPOS_CONFIGURED_SNTP ON)", config.cmake_source(value))
        for target in ("esp32h2", "esp32h21", "esp32h4", "unknown"):
            with self.subTest(target=target), self.assertRaises(config.ConfigError):
                config.validate({"espos": {"name": "bad-target"}, "sntp": {"enabled": True}}, target)
        doc = self.base(); doc["sntp"] = {"enabled": True}
        with self.assertRaisesRegex(config.ConfigError, "wifi.enabled"):
            config.validate(doc)

    def test_both_automatic_actions_disabled_is_explicit_library_only(self):
        doc = self.base(); doc["libraries"] = {"sntp": True}
        doc["sntp"] = {"enabled": False, "sync_on_startup": False, "daily_sync": False}
        self.assertTrue(config.validate(doc).sntp)
        doc["sntp"]["enabled"] = True; doc["wifi"]["enabled"] = True
        with self.assertRaisesRegex(config.ConfigError, "library-only"):
            config.validate(doc)

    def test_strict_dns_ipv4_and_boundary_hostnames(self):
        longest = ".".join(("a"*63, "b"*63, "c"*63, "d"*61))
        for server in ("pool.ntp.org", "0.pool.ntp.org", "time.example.", "localhost", "A-1.example",
                       "0.0.0.0", "255.255.255.255", "10.0.2.2", longest):
            with self.subTest(server=server):
                self.assertEqual(config.sntp_settings({"server": server}).server, server)
        for server in (None, True, 123, "", "x"*254, "x"*64+".org", "-host.test", "host-.test",
                       ".host", "host..test", "host..", "a_b.test", "é.test", "http://pool.ntp.org",
                       "host:123", "::1", " host", "host ", "host\n", "host\t", "1.2.3", "123",
                       "01.2.3.4", "1.2.3.256", "1.2.3.4.", "1.2.3.-4", 'x";bad'):
            with self.subTest(server=server), self.assertRaises(config.ConfigError):
                config.sntp_settings({"server": server})

    def test_settings_mapping_flags_and_timeout_are_strict(self):
        for value in (None, [], 1, {"extra": True}, {"enabled": 1}, {"sync_on_startup": "true"},
                      {"daily_sync": None}, {"timeout_ms": True}, {"timeout_ms": 999},
                      {"timeout_ms": 120001}, {"timeout_ms": 15000.0}, {"timeout_ms": "15000"}):
            with self.subTest(value=value), self.assertRaises(config.ConfigError):
                config.sntp_settings(value)
        for timeout in (1000, 15000, 120000):
            self.assertEqual(config.sntp_settings({"timeout_ms": timeout}).timeout_ms, timeout)

    def test_core_sntp_protocol_library_remains_independent(self):
        doc = self.base(); doc["libraries"] = {"core_sntp": True}
        value = config.validate(doc)
        self.assertTrue(value.core_sntp)
        self.assertFalse(value.sntp or value.sntp_settings.enabled or value.task_scheduler)

    def test_regeneration_rewrites_header_and_managed_selection_together(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for enabled in (True, False, True):
                doc = self.base(); doc["wifi"]["enabled"] = enabled
                doc["libraries"] = {"sntp": enabled}
                doc["sntp"] = {"enabled": enabled, "server": "10.0.2.2" if enabled else "pool.ntp.org",
                               "sync_on_startup": enabled, "daily_sync": False, "timeout_ms": 1000 if enabled else 15000}
                config.generate(config.validate(doc), output)
                header = (output / "espos_sntp_config.h").read_text()
                self.assertIn(f'#define ESPOS_SNTP_SERVER "{doc["sntp"]["server"]}"', header)
                self.assertIn(f"#define ESPOS_SNTP_SYNC_ON_STARTUP {str(enabled).lower()}", header)
                self.assertIn("#define ESPOS_SNTP_DAILY_SYNC false", header)
                self.assertIn(f'#define ESPOS_SNTP_TIMEOUT_MS {doc["sntp"]["timeout_ms"]}u', header)
                cmake = (output / "espos_components.cmake").read_text()
                self.assertIn(f"set(ESPOS_CONFIGURED_SNTP {'ON' if enabled else 'OFF'})", cmake)
                self.assertEqual(cmake.count("set(ESPOS_USE_SNTP "), 1)
                (output / "application-note.txt").write_text("preserved")
            self.assertEqual((output / "application-note.txt").read_text(), "preserved")


if __name__ == "__main__":
    unittest.main()

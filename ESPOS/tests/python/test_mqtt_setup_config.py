"""Configured MQTT, project-local secrets, TLS and automatic Agent selection."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import espos_config as config

PEM = "-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n"


class MqttSetupConfigurationTests(unittest.TestCase):
    def base(self, tls=False):
        return {"espos": {"name": "mqtt-node", "profile": "minimal"}, "wifi": {"enabled": True},
                "mqtt": {"enabled": True, "broker": "broker.example.test", "tls": tls}}

    def test_defaults_and_old_library_only_remain_manual(self):
        for libraries in ({}, {"mqtt": True}, {"mqtt_agent": True}):
            value = config.validate({"espos": {"name": "old", "profile": "minimal"}, "libraries": libraries})
            self.assertFalse(value.mqtt_settings.enabled or value.wifi_enabled)
            self.assertIn("set(ESPOS_CONFIGURED_MQTT OFF)", config.cmake_source(value))
            self.assertIn("#define ESPOS_MQTT_ENABLED 0", config.mqtt_config_header(value.mqtt_settings))

    def test_automatic_agent_includes_its_dependencies_and_requires_wifi(self):
        value = config.validate(self.base())
        self.assertTrue(value.mqtt_agent and value.mqtt and value.grasp and value.task_scheduler)
        self.assertFalse(value.sntp or value.core_mqtt or value.core_mqtt_agent)
        self.assertEqual(value.mqtt_settings.port, 1883)
        self.assertIn("set(ESPOS_CONFIGURED_MQTT ON)", config.cmake_source(value))
        doc = self.base(); doc["wifi"]["enabled"] = False
        with self.assertRaisesRegex(config.ConfigError, "wifi.enabled"):
            config.validate(doc)
        for target in ("esp32h2", "esp32h4", "unknown"):
            with self.assertRaisesRegex(config.ConfigError, "Wi-Fi-capable"):
                config.validate(self.base(), target)

    def test_broker_and_protocol_fields_are_strict(self):
        for broker in ("broker.example.test", "BROKER.example.test.", "mqtt", "192.0.2.1", "2001:db8::1", "::1"):
            doc = self.base(); doc["mqtt"]["broker"] = broker
            self.assertEqual(config.validate(doc).mqtt_settings.broker, broker)
        for values in (None, [], {"password": "must-use-file"}, {"enabled": 1}, {"tls": "true"},
                       {"sync_time": 1}, {"allow_plaintext_credentials": 1}, {"port": True},
                       {"port": 0}, {"port": 65536}, {"connect_timeout_ms": 0}, {"connect_timeout_ms": 120001},
                       {"retry_seconds": 0}, {"retry_seconds": 3601}, {"poll_interval_ms": 1001},
                       {"keepalive_seconds": 0}, {"keepalive_seconds": 65536}, {"username": "line\nbreak"},
                       {"client_id": "é"*65}, {"client_id": "bad\ud800"}, {"username": "bad\U0010ffff"},
                       {"username": "bad\ufdd0"}, {"client_id": "bad\ufdef"}):
            with self.subTest(values=repr(values)), self.assertRaises(config.ConfigError):
                config.mqtt_settings(values, Path.cwd())
        for broker in (None, 1, "", "mqtt://broker", "broker:1883", "bad..name", "0.0.0.0", "224.0.0.1",
                       "::ffff:224.0.0.1", "01.2.3.4", "fe80::1", "fe80::1%1", "broker/path", "broker "):
            doc = self.base(); doc["mqtt"]["broker"] = broker
            with self.subTest(broker=broker), self.assertRaises(config.ConfigError):
                config.validate(doc)

    def test_tls_requires_a_ca_and_defaults_to_time_sync(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); (base/"ca.pem").write_bytes(PEM.encode("ascii"))
            doc = self.base(True)
            with self.assertRaisesRegex(config.ConfigError, "ca_certificate"):
                config.validate(doc, base_directory=base)
            doc["mqtt"]["ca_certificate"] = "ca.pem"
            doc["sntp"] = {"enabled": False, "server": "ntp.example.test", "daily_sync": False, "sync_on_startup": False}
            value = config.validate(doc, base_directory=base)
            self.assertTrue(value.sntp and value.sntp_settings.enabled and value.sntp_settings.sync_on_startup)
            self.assertEqual(value.sntp_settings.server, "ntp.example.test")
            self.assertFalse(value.sntp_settings.daily_sync)
            self.assertEqual(value.mqtt_settings.port, 8883)
            self.assertEqual(value.mqtt_settings.ca_pem, PEM)
            header = config.mqtt_config_header(value.mqtt_settings)
            self.assertIn('#define ESPOS_MQTT_SERVER_NAME "broker.example.test"', header)
            self.assertIn("#define ESPOS_MQTT_TLS 1", header)
            doc["mqtt"]["sync_time"] = False
            self.assertFalse(config.validate(doc, base_directory=base).sntp_settings.enabled)

    def test_private_password_is_read_exactly_and_redacted_elsewhere(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); secret = 'private-test-P@ss "á"'
            password = base/"secret.txt"; password.write_text(secret, encoding="utf-8")
            doc = self.base(); doc["mqtt"].update(username="panel", password_file="secret.txt", allow_plaintext_credentials=True)
            value = config.validate(doc, base_directory=base)
            self.assertEqual(value.mqtt_settings.password, secret)
            self.assertNotIn(secret, repr(value))
            self.assertNotIn(secret, config.cmake_source(value))
            self.assertIn(password.as_posix(), config.cmake_source(value))
            self.assertNotIn(secret, str(doc))
            self.assertIn(config.cpp_literal(secret), config.mqtt_config_header(value.mqtt_settings))
            doc["mqtt"]["allow_plaintext_credentials"] = False
            with self.assertRaisesRegex(config.ConfigError, "allow_plaintext_credentials"):
                config.validate(doc, base_directory=base)
            doc["mqtt"]["allow_plaintext_credentials"] = True; doc["mqtt"]["username"] = ""
            with self.assertRaisesRegex(config.ConfigError, "username"):
                config.validate(doc, base_directory=base)

    def test_password_control_bytes_have_portable_cpp_escapes(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); secret = "test\x01\x1b\x7f\\\"A"
            (base/"secret.txt").write_bytes(secret.encode("utf-8"))
            doc = self.base(); doc["mqtt"].update(username="panel", password_file="secret.txt", allow_plaintext_credentials=True)
            value = config.validate(doc, base_directory=base)
            self.assertEqual(value.mqtt_settings.password, secret)
            literal = config.cpp_literal(secret)
            self.assertNotIn("\\u0001", literal)
            self.assertEqual(literal, '"' + ''.join(f"\\x{byte:02x}" for byte in secret.encode("utf-8")) + '"')
            self.assertIn("#define ESPOS_MQTT_PASSWORD " + literal, config.mqtt_config_header(value.mqtt_settings))

    def test_optional_root_dot_is_removed_before_bounded_runtime_lookup(self):
        hostname = ".".join(["a"*63, "b"*63, "c"*63, "d"*61])
        self.assertEqual(len(hostname), 253)
        doc = self.base(); doc["mqtt"]["broker"] = hostname + "."
        value = config.validate(doc)
        self.assertEqual(value.mqtt_settings.broker, hostname + ".")
        self.assertIn('#define ESPOS_MQTT_BROKER "' + hostname + '"', config.mqtt_config_header(value.mqtt_settings))

    def test_missing_malformed_and_oversize_inputs_do_not_echo_secrets(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); doc = self.base()
            doc["mqtt"].update(username="panel", password_file="secret.txt", allow_plaintext_credentials=True)
            for data in (b"unsafe-test-secret\n", b"unsafe-test-secret\0", b"unsafe-test-secret\r", b"\xff", b"x"*1025):
                (base/"secret.txt").write_bytes(data)
                with self.assertRaises(config.ConfigError) as caught:
                    config.validate(doc, base_directory=base)
                self.assertNotIn("unsafe-test-secret", str(caught.exception))
            (base/"secret.txt").write_bytes(b"")
            self.assertEqual(config.validate(doc, base_directory=base).mqtt_settings.password, "")
            (base/"secret.txt").unlink()
            with self.assertRaisesRegex(config.ConfigError, "readable"):
                config.validate(doc, base_directory=base)
            doc = self.base(True); doc["mqtt"]["ca_certificate"] = "ca.pem"
            for data in (b"no cert here", b"\xff", b"x"*16385, PEM.encode()+b"\0",
                         PEM.encode()+b"-----BEGIN PRIVATE KEY-----", b"-----END CERTIFICATE-----\n-----BEGIN CERTIFICATE-----"):
                (base/"ca.pem").write_bytes(data)
                with self.assertRaises(config.ConfigError):
                    config.validate(doc, base_directory=base)

    def test_inactive_secrets_and_certs_are_not_loaded_or_embedded(self):
        doc = self.base(True); doc["mqtt"].update(enabled=False, password_file="missing-private.txt", ca_certificate="missing-ca.pem")
        value = config.validate(doc)
        self.assertEqual(value.mqtt_settings.password, "")
        self.assertEqual(value.mqtt_settings.ca_pem, "")
        self.assertNotIn("missing-private", config.cmake_source(value))

    def test_regeneration_refreshes_secret_header_without_changing_public_config(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); output = base/"generated"
            password = base/"secret.txt"; password.write_text("first-test-secret")
            doc = self.base(); doc["mqtt"].update(username="panel", password_file="secret.txt", allow_plaintext_credentials=True,
                                               port=12345, client_id="office-panel", keepalive_seconds=30)
            before_doc = deepcopy(doc)
            config.generate(config.validate(doc, base_directory=base), output)
            self.assertIn('ESPOS_MQTT_PASSWORD "first-test-secret"', (output/"espos_mqtt_config.h").read_text())
            password.write_text("second-test-secret")
            config.generate(config.validate(doc, base_directory=base), output)
            header = (output/"espos_mqtt_config.h").read_text()
            self.assertIn('ESPOS_MQTT_PASSWORD "second-test-secret"', header)
            self.assertNotIn("first-test-secret", header)
            self.assertEqual(doc, before_doc)
            self.assertNotIn("second-test-secret", (output/"espos_components.cmake").read_text())
            self.assertIn("ESPOS_MQTT_PORT 12345u", header)
            self.assertIn('ESPOS_MQTT_CLIENT_ID "office-panel"', header)


if __name__ == "__main__":
    unittest.main()

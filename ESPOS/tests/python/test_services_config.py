"""Optional services: schemas, private inputs, dependency closure and partitions."""
from copy import deepcopy
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/python"))
import espos_config as config
import service_config as services

CERT = "-----BEGIN CERTIFICATE-----\nQ0VSVA==\n-----END CERTIFICATE-----\n"
KEY = "-----BEGIN PRIVATE KEY-----\nS0VZ\n-----END PRIVATE KEY-----\n"
TOKEN = "unique-admin-token-that-is-not-public-0123456789"


class ServicesConfigurationTests(unittest.TestCase):
    def base(self, **selected):
        return {"espos": {"name": "service-node", "profile": "minimal"},
                "wifi": {"enabled": True}, "libraries": selected}

    def parse(self, value=None, base=None):
        return services.parse({} if value is None else value, base or ROOT)

    def asset(self, directory, name, content):
        path = Path(directory) / name
        path.write_bytes(content.encode("ascii") if isinstance(content, str) else content)
        return path

    def http_assets(self, directory):
        self.asset(directory, "token.txt", TOKEN)
        self.asset(directory, "cert.pem", CERT)
        self.asset(directory, "key.pem", KEY)
        return {"enabled": True, "tls": True, "token_file": "token.txt",
                "server_certificate": "cert.pem", "private_key_file": "key.pem"}

    def generated(self, document, source_root=ROOT):
        value = config.validate(document)
        return services.outputs(value, source_root, Path(source_root) / "build/generated")

    def test_all_seven_defaults_are_independent_and_inert(self):
        value = self.parse()
        self.assertEqual(tuple(value.values), services.LIBRARIES)
        self.assertEqual(value.values, services.DEFAULTS)
        self.assertFalse(value.any_enabled)
        self.assertEqual(value.inputs, ())
        self.assertEqual(value.material, {})
        self.assertTrue(value.values["ota_manager"]["require_signed"])
        self.assertFalse(value.values["ota_manager"]["auto_reboot"])
        self.assertEqual(value.values["diagnostics"]["watchdog_timeout_ms"], 0)
        value.values["app_state"]["queue_capacity"] = 17
        self.assertEqual(self.parse().values["app_state"]["queue_capacity"], 32)

    def test_sections_fields_and_exact_boolean_integer_types(self):
        for value in ([], "services", True, {"unknown": {}}, {"diagnostics": []},
                      {"diagnostics": {"typo": 1}}):
            with self.subTest(value=value), self.assertRaises(services.ServiceError):
                services.parse(value, ROOT)
        for name, defaults in services.DEFAULTS.items():
            for key, default in defaults.items():
                invalid = (0, 1, "true", None) if type(default) is bool else (True, 1.0, "1", None) if type(default) is int else (None, [], 1, True)
                for item in invalid:
                    with self.subTest(name=name, key=key, item=item), self.assertRaises(services.ServiceError):
                        self.parse({name: {key: item}})

    def test_every_numeric_range_and_domain_boundary(self):
        special = {("ota_manager", "flash_capacity_mib"), ("ota_manager", "slot_size_kib")}
        for (name, key), (minimum, maximum) in services.RANGES.items():
            if (name, key) in special:
                continue
            for value in (minimum, maximum):
                with self.subTest(name=name, key=key, accepted=value):
                    self.assertEqual(self.parse({name: {key: value}}).values[name][key], value)
            for value in (minimum - 1, maximum + 1):
                with self.subTest(name=name, key=key, rejected=value), self.assertRaises(services.ServiceError):
                    self.parse({name: {key: value}})
        for size in (2, 4, 8, 16, 32, 64, 128):
            self.parse({"ota_manager": {"flash_capacity_mib": size}})
        for size in (0, 1, 3, 12, 129):
            with self.assertRaises(services.ServiceError):
                self.parse({"ota_manager": {"flash_capacity_mib": size}})
        for size in (0, 512, 576, 65536):
            self.parse({"ota_manager": {"slot_size_kib": size}})
        for size in (1, 256, 511, 513, 65537):
            with self.assertRaises(services.ServiceError):
                self.parse({"ota_manager": {"slot_size_kib": size}})

    def test_text_rejects_controls_unpaired_surrogates_and_oversized_fields(self):
        for value in ("x\n", "x\x00", "x\x7f", "x\x85", "\ud800", "a" * 2049):
            with self.subTest(value=repr(value)), self.assertRaises(services.ServiceError):
                self.parse({"ota_manager": {"ca_certificate": value}})
        for key in ("partition", "namespace"):
            self.parse({"runtime_settings": {key: "a" * 15}})
            for label in ("", "a" * 16, "space here", "日本", "bad,label", "../nvs"):
                with self.subTest(key=key, label=label), self.assertRaises(services.ServiceError):
                    self.parse({"runtime_settings": {key: label}})
        with self.assertRaisesRegex(services.ServiceError, "differ"):
            self.parse({"runtime_settings": {"namespace": "espos_secrets"}})

    def test_mdns_dns_label_and_utf8_instance_bounds(self):
        for hostname in ("a", "esp-os", "A" * 63):
            self.parse({"mdns_service": {"hostname": hostname}})
        for hostname in ("", "-bad", "bad-", "a.local", "a" * 64, "é"):
            with self.assertRaises(services.ServiceError):
                self.parse({"mdns_service": {"hostname": hostname}})
        self.parse({"mdns_service": {"instance": "é" * 31 + "a"}})
        for instance in ("", "é" * 32, "bad\rname"):
            with self.assertRaises(services.ServiceError):
                self.parse({"mdns_service": {"instance": instance}})

    def test_https_urls_are_bounded_and_do_not_carry_credentials(self):
        for url in ("", "https://updates.example.test/fw.bin", "https://[::1]:8443/fw?version=2"):
            self.parse({"ota_manager": {"url": url}})
        for url in ("http://example.test/fw", "HTTPS://example.test/fw", "https://",
                    "https://user:password@example.test/fw", "https://example.test/fw#",
                    "https://example.test/fw#fragment", "https://example.test:70000/fw",
                    "https://example.test/hello world", "https://example.test/a\\b",
                    "https://é.test/fw", "https://x/" + "a" * 1014):
            with self.subTest(url=url), self.assertRaises(services.ServiceError):
                self.parse({"ota_manager": {"url": url}})

    def test_outbox_path_is_a_canonical_bounded_mount_child(self):
        for path in ("/fat/mqtt-outbox", "/fat/" + "a" * 155):
            self.parse({"mqtt_outbox": {"directory": path}})
        for path in ("", "/", "fat/outbox", "/fat/", "/fat//x", "/fat/./x", "/fat/../x",
                     "/fat/..backup", "/fat/a\\b", "/fat/" + "a" * 156):
            with self.subTest(path=path), self.assertRaises(services.ServiceError):
                self.parse({"mqtt_outbox": {"directory": path}})

    def test_inactive_inputs_are_never_opened_or_embedded(self):
        value = {"ota_manager": {"ca_certificate": "missing-ca.pem"},
                 "http_service": {"tls": True, "server_certificate": "missing-cert.pem",
                                  "private_key_file": "missing-key.pem", "token_file": "missing-token"}}
        with patch.object(Path, "open", side_effect=AssertionError("inactive read")):
            parsed = self.parse(value)
        self.assertEqual(parsed.inputs, ())
        self.assertEqual(parsed.material, {})
        text = services.header(parsed, config.cpp_literal)
        for macro in ("ESPOS_OTA_CA_PEM", "ESPOS_HTTP_TOKEN", "ESPOS_HTTP_PRIVATE_KEY_PEM", "ESPOS_HTTP_SERVER_CERT_PEM"):
            self.assertIn(f'#define {macro} ""', text)
        self.assertNotIn("missing-", text)

    def test_active_tls_inputs_are_resolved_private_and_correctly_escaped(self):
        with tempfile.TemporaryDirectory() as directory:
            http = self.http_assets(directory)
            self.asset(directory, "ca.pem", CERT)
            parsed = self.parse({"http_service": http, "ota_manager": {"enabled": True, "ca_certificate": "ca.pem"}}, directory)
            self.assertEqual(len(parsed.inputs), 4)
            self.assertTrue(all(Path(path).is_absolute() for path in parsed.inputs))
            self.assertNotIn(TOKEN, repr(parsed))
            self.assertNotIn("S0VZ", repr(parsed))
            text = services.header(parsed, config.cpp_literal)
            self.assertIn(f"#define ESPOS_HTTP_TOKEN {config.cpp_literal(TOKEN)}", text)
            self.assertIn(config.cpp_literal(KEY), text)
            self.assertIn(config.cpp_literal(CERT), text)
            self.assertNotIn("key.pem", text)

    def test_http_without_tls_loads_only_token_even_with_tls_preferences(self):
        with tempfile.TemporaryDirectory() as directory:
            self.asset(directory, "token.txt", TOKEN + "\r\n")
            parsed = self.parse({"http_service": {"enabled": True, "token_file": "token.txt",
                "private_key_file": "missing-key", "server_certificate": "missing-cert"}}, directory)
            self.assertEqual(len(parsed.inputs), 1)
            self.assertEqual(parsed.material[("http_service", "token_file")], TOKEN)
            self.assertNotIn(("http_service", "private_key_file"), parsed.material)

    def test_http_token_bounds_and_errors_do_not_echo_private_contents(self):
        with tempfile.TemporaryDirectory() as directory:
            for token in ("a" * 32, "a" * 96, TOKEN + "\n", TOKEN + "\r\n"):
                self.asset(directory, "token.txt", token)
                self.parse({"http_service": {"enabled": True, "token_file": "token.txt"}}, directory)
            for token in ("", "a" * 31, "a" * 97, TOKEN + "\n\n\n", TOKEN + " ",
                          " " + TOKEN, TOKEN + "\0", TOKEN[:8] + "\n" + TOKEN[8:], b"\xff" * 40):
                self.asset(directory, "token.txt", token)
                with self.subTest(token=repr(token)), self.assertRaises(services.ServiceError) as caught:
                    self.parse({"http_service": {"enabled": True, "token_file": "token.txt"}}, directory)
                self.assertNotIn(TOKEN, str(caught.exception))
            with self.assertRaisesRegex(services.ServiceError, "required"):
                self.parse({"http_service": {"enabled": True}}, directory)

    def test_certificate_and_key_file_format_size_and_encryption_policy(self):
        with tempfile.TemporaryDirectory() as directory:
            for content in ("", "plain certificate", CERT + KEY, CERT + "\0", b"\xff", "x" * 65537):
                self.asset(directory, "bad.pem", content)
                with self.subTest(content=repr(content)[:60]), self.assertRaises(services.ServiceError):
                    self.parse({"ota_manager": {"enabled": True, "ca_certificate": "bad.pem"}}, directory)
            self.asset(directory, "bad.pem", CERT + " " * (65536 - len(CERT)))
            self.parse({"ota_manager": {"enabled": True, "ca_certificate": "bad.pem"}}, directory)
            http = self.http_assets(directory)
            for key in ("-----BEGIN ENCRYPTED PRIVATE KEY-----\nS0VZ\n-----END ENCRYPTED PRIVATE KEY-----",
                        "-----BEGIN RSA PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\n-----END RSA PRIVATE KEY-----",
                        "-----BEGIN PRIVATE KEY-----\nS0VZ\n-----END RSA PRIVATE KEY-----", "invalid-private-key-material"):
                self.asset(directory, "key.pem", key)
                with self.assertRaisesRegex(services.ServiceError, "unencrypted") as caught:
                    self.parse({"http_service": http}, directory)
                self.assertNotIn("S0VZ", str(caught.exception))
            for kind in ("", "RSA ", "EC "):
                self.asset(directory, "key.pem", f"-----BEGIN {kind}PRIVATE KEY-----\nS0VZ\n-----END {kind}PRIVATE KEY-----")
                self.parse({"http_service": http}, directory)

    def test_all_library_only_selections_remain_without_automatic_start(self):
        doc = self.base(**{name: True for name in services.LIBRARIES})
        doc["wifi"]["enabled"] = False
        value = config.validate(doc)
        for name in services.LIBRARIES:
            self.assertTrue(getattr(value, name))
            self.assertFalse(value.services.enabled(name))
        self.assertTrue(value.grasp and value.mqtt_agent and value.mqtt and value.task_scheduler)
        self.assertFalse(value.services.any_enabled)
        self.assertIn("set(ESPOS_CONFIGURED_OPTIONAL_SERVICES OFF)", config.cmake_source(value))

    def test_automatic_services_select_their_library_and_dependencies(self):
        for name in ("runtime_settings", "diagnostics", "app_state", "mdns_service", "ota_manager"):
            doc = self.base()
            doc["services"] = {name: {"enabled": True}}
            value = config.validate(doc)
            self.assertTrue(getattr(value, name) and value.grasp)
            self.assertIn("set(ESPOS_CONFIGURED_OPTIONAL_SERVICES ON)", config.cmake_source(value))
        for name in ("mdns_service", "ota_manager"):
            doc = self.base()
            doc["wifi"]["enabled"] = False
            doc["services"] = {name: {"enabled": True}}
            with self.assertRaises(config.ConfigError):
                config.validate(doc)

    def test_automatic_http_has_authentication_wifi_and_port_conflict_checks(self):
        with tempfile.TemporaryDirectory() as directory:
            self.asset(directory, "token.txt", TOKEN)
            doc = self.base()
            doc["services"] = {"http_service": {"enabled": True, "token_file": "token.txt"}}
            value = config.validate(doc, base_directory=directory)
            self.assertTrue(value.http_service)
            doc["wifi"]["enabled"] = False
            with self.assertRaisesRegex(config.ConfigError, "Wi-Fi"):
                config.validate(doc, base_directory=directory)
            doc["wifi"]["enabled"] = True
            doc["upnp"] = {"enabled": True, "http_port": 8081}
            with self.assertRaisesRegex(config.ConfigError, "different ports"):
                config.validate(doc, base_directory=directory)

    def outbox_document(self):
        doc = self.base()
        doc["libraries"]["fat_filesystem"] = True
        doc["fat_filesystem"] = {"backend": "internal_flash", "partition_size_kib": 512}
        doc["mqtt"] = {"enabled": True, "broker": "broker.example.test", "tls": False}
        doc["services"] = {"mqtt_outbox": {"enabled": True}}
        return doc

    def test_outbox_dependency_closure_mount_and_compaction_budget(self):
        doc = self.outbox_document()
        value = config.validate(doc)
        self.assertTrue(value.mqtt_outbox and value.mqtt_agent and value.fat_filesystem)
        for mutate in (lambda d: d.pop("fat_filesystem"),
                       lambda d: d["mqtt"].update(enabled=False),
                       lambda d: d["libraries"].update(fat_filesystem=False),
                       lambda d: d["services"]["mqtt_outbox"].update(directory="/other/outbox"),
                       lambda d: d["services"]["mqtt_outbox"].update(max_bytes=262145)):
            changed = deepcopy(doc)
            mutate(changed)
            with self.assertRaises(config.ConfigError):
                config.validate(changed)

    def test_sdk_defaults_are_selection_gated_and_round_watchdog_up(self):
        parsed = self.parse({"diagnostics": {"watchdog_timeout_ms": 1001, "core_dump": True},
                             "http_service": {"tls": True}})
        flags = {name: False for name in services.LIBRARIES}
        self.assertNotIn("CONFIG_", services.sdk_defaults(parsed, flags))
        flags.update(diagnostics=True, http_service=True, mdns_service=True, ota_manager=True)
        text = services.sdk_defaults(parsed, flags)
        for expected in ("CONFIG_ESP_TASK_WDT_TIMEOUT_S=2", "CONFIG_ESP_TASK_WDT_INIT=y",
                         "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y", "CONFIG_MDNS_ENABLE_CONSOLE_CLI=n",
                         "CONFIG_MDNS_ENABLE_BROWSE=n", "CONFIG_ESP_HTTPS_SERVER_ENABLE=y",
                         "CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y", "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y",
                         "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y"):
            self.assertIn(expected, text)

    def test_header_round_trips_all_service_flags_and_utf8_strings(self):
        with tempfile.TemporaryDirectory() as directory:
            sections = {name: {"enabled": True} for name in services.LIBRARIES}
            sections["http_service"] = self.http_assets(directory)
            sections["mdns_service"]["instance"] = 'Kitchen "á" panel'
            parsed = self.parse(sections, directory)
            text = services.header(parsed, config.cpp_literal)
            for name in services.LIBRARIES:
                self.assertIn(f"#define ESPOS_SERVICE_{name.upper()}_ENABLED 1", text)
            self.assertIn(config.cpp_literal('Kitchen "á" panel'), text)
            self.assertIn("#define ESPOS_OTA_REQUIRE_SIGNED true", text)
            self.assertIn("#define ESPOS_OTA_AUTO_REBOOT false", text)

    def test_active_file_failures_are_redacted_and_inactive_preferences_survive(self):
        with tempfile.TemporaryDirectory() as directory:
            for path in ("missing.pem", "."):
                with self.assertRaises(services.ServiceError) as caught:
                    self.parse({"ota_manager": {"enabled": True, "ca_certificate": path}}, directory)
                self.assertNotIn(directory, str(caught.exception))
            settings = self.parse({"http_service": {"token_file": "preserved.txt", "tls": True}}, directory)
            self.assertEqual(settings.values["http_service"]["token_file"], "preserved.txt")
            self.assertEqual(settings.material, {})

    def test_automatic_ota_enables_startup_time_sync_but_library_only_does_not(self):
        doc = self.base(ota_manager=True)
        value = config.validate(doc)
        self.assertFalse(value.sntp_settings.enabled)
        doc["services"] = {"ota_manager": {"enabled": True}}
        value = config.validate(doc)
        self.assertTrue(value.sntp and value.sntp_settings.enabled and value.sntp_settings.sync_on_startup)

    def test_generated_header_is_the_only_artifact_with_private_material(self):
        with tempfile.TemporaryDirectory() as directory:
            doc = self.base()
            doc["services"] = {"http_service": self.http_assets(directory)}
            value = config.validate(doc, base_directory=directory)
            output = Path(directory) / "generated"
            config.generate(value, output)
            self.assertIn(TOKEN, (output / "espos_services_config.h").read_text())
            for path in output.rglob("*"):
                if path.is_file() and path.name != "espos_services_config.h":
                    text = path.read_text()
                    self.assertNotIn(TOKEN, text, path.name)
                    self.assertNotIn("S0VZ", text, path.name)

    def test_sdk_widget_classes_are_retained_only_for_selected_state_with_lvgl(self):
        for state, display in ((True, True), (False, True), (True, False)):
            doc = self.base(app_state=state)
            if display:
                doc["espos"]["profile"] = "full"
                doc["lvgl"] = {"enabled": True}
            text = self.generated(doc)["sdkconfig.services.defaults"]
            for widget in ("LABEL", "BAR", "SLIDER", "SWITCH"):
                self.assertEqual(f"CONFIG_LV_USE_{widget}=y" in text, state and display)


class ServicePartitionTests(unittest.TestCase):
    base = ServicesConfigurationTests.base
    generated = ServicesConfigurationTests.generated

    def layout(self, document=None, root=None):
        doc = document or self.base(ota_manager=True)
        result = self.generated(doc, root or ROOT)
        self.assertIn("partitions.services.generated.csv", result)
        capacity = config.validate(doc).services.values["ota_manager"]["flash_capacity_mib"] * 1048576
        if "CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y" in result["sdkconfig.services.defaults"]:
            capacity = 16 * 1048576
        return services.parse_partitions(result["partitions.services.generated.csv"], capacity), result

    def test_minimal_ota_has_two_equal_aligned_slots_and_keeps_nvs_phy(self):
        parts, result = self.layout()
        named = {part.name: part for part in parts}
        self.assertEqual((named["nvs"].offset, named["nvs"].size), (0x9000, 0x6000))
        self.assertEqual((named["phy_init"].offset, named["phy_init"].size), (0xf000, 0x1000))
        self.assertEqual(named["otadata"].size, 0x2000)
        self.assertEqual(named["ota_0"].size, named["ota_1"].size)
        for index in range(2):
            self.assertEqual(named[f"ota_{index}"].offset % 0x10000, 0)
            self.assertEqual(named[f"ota_{index}"].size % 0x10000, 0)
            self.assertGreaterEqual(named[f"ota_{index}"].size, 0x80000)
        self.assertNotIn("factory", named)
        self.assertIn("CONFIG_PARTITION_TABLE_CUSTOM=y", result["sdkconfig.services.defaults"])
        self.assertIn("CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y", result["sdkconfig.services.defaults"])
        self.assertEqual(result, self.generated(self.base(ota_manager=True)))

    def test_full_ngram_readonly_and_fat_offsets_are_preserved(self):
        doc = self.base(ota_manager=True, fat_filesystem=True)
        doc["espos"]["profile"] = "full"
        doc["fat_filesystem"] = {"backend": "internal_flash", "partition_size_kib": 512}
        parts, _ = self.layout(doc)
        named = {part.name: part for part in parts}
        self.assertEqual((named["ngram"].offset, named["ngram"].size, named["ngram"].flags),
                         (0x310000, 0x20000, "readonly"))
        self.assertEqual((named["storage"].offset, named["storage"].size), (0x330000, 0x80000))

    def test_diagnostics_only_preserves_factory_and_adds_exact_64k_crash(self):
        doc = self.base(diagnostics=True)
        doc["services"] = {"diagnostics": {"core_dump": True}}
        parts, result = self.layout(doc)
        named = {part.name: part for part in parts}
        self.assertEqual(named["factory"].offset, 0x10000)
        self.assertEqual(named["factory"].size, 0x100000)
        self.assertEqual(named["coredump"].size, 0x10000)
        self.assertNotIn("ota_0", named)
        self.assertIn("CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y", result["sdkconfig.services.defaults"])

    def test_ota_plus_crash_and_requested_slot_size(self):
        doc = self.base(ota_manager=True, diagnostics=True)
        doc["services"] = {"ota_manager": {"slot_size_kib": 512}, "diagnostics": {"core_dump": True}}
        parts, _ = self.layout(doc)
        named = {part.name: part for part in parts}
        self.assertEqual(named["ota_0"].size, 512 * 1024)
        self.assertEqual(named["ota_1"].size, 512 * 1024)
        self.assertEqual(named["coredump"].size, 64 * 1024)

    def test_existing_project_selected_table_wins_and_existing_ota_is_reused(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            table = ("nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\n"
                     "otadata,data,ota,0x10000,0x2000\n"
                     "ota_0,app,ota_0,0x20000,0x100000\nota_1,app,ota_1,0x120000,0x100000\n"
                     "my_data,data,0x40,0x220000,0x10000,readonly\n")
            (root / "chosen.csv").write_text(table)
            (root / "sdkconfig.project.defaults").write_text('CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="chosen.csv"\n')
            (root / "partitions.ota.csv").write_text("invalid fallback")
            parts, result = self.layout(root=root)
            named = {part.name: part for part in parts}
            self.assertEqual(named["my_data"].offset, 0x220000)
            self.assertEqual(named["ota_1"].offset, 0x120000)
            self.assertIn("chosen.csv", result["espos_service_partitions.cmake"])
            self.assertIn("sdkconfig.project.defaults", result["espos_service_partitions.cmake"])
            self.assertEqual((root / "chosen.csv").read_text(), table)

    def test_selected_project_fat_layout_is_not_appended_twice(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "partitions.fat.csv").write_text(services._MINIMAL_PARTITIONS + "storage,data,fat,0x110000,512K\n")
            doc = self.base(ota_manager=True, fat_filesystem=True)
            doc["fat_filesystem"] = {"backend": "internal_flash"}
            parts, _ = self.layout(doc, root)
            self.assertEqual(sum(part.name == "storage" for part in parts), 1)
            self.assertEqual(next(part.offset for part in parts if part.name == "storage"), 0x110000)
            doc["fat_filesystem"]["partition_size_kib"] = 256
            with self.assertRaisesRegex(services.ServiceError, "FAT"):
                self.generated(doc, root)

    def test_partition_parser_rejects_overlap_alignment_duplicates_and_bad_numbers(self):
        base = services._MINIMAL_PARTITIONS
        for suffix in ("nvs,data,nvs,0x120000,4K\n", "bad,data,nvs,0x10001,4K\n",
                       "bad,data,nvs,0x10000,4K\n", "bad,data,nvs,0x120000,1\n",
                       "bad,data,nvs,0x120000,4K+4K\n", "bad,data,nvs,0x400000,4K\n",
                       "bad,data,nvs,0x120000,4K,injected\n"):
            with self.subTest(suffix=suffix), self.assertRaises(services.ServiceError):
                services.parse_partitions(base + suffix, 4 * 1048576)
        with self.assertRaises(services.ServiceError):
            services.parse_partitions("only,data,nvs,0x9000,4K", 4 * 1048576)
        parts = services.parse_partitions("nvs,data,nvs,,24K\nphy_init,data,phy,,4K\nfactory,0,0,,1M\n", 4 * 1048576)
        self.assertEqual(parts[-1].offset, 0x10000)

    def test_capacity_shortfall_partial_ota_and_existing_unequal_slots_fail_closed(self):
        doc = self.base(ota_manager=True)
        doc["services"] = {"ota_manager": {"slot_size_kib": 2048}}
        with self.assertRaisesRegex(services.ServiceError, "fit"):
            self.generated(doc)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for table in (
                services._MINIMAL_PARTITIONS + "otadata,data,ota,0x110000,0x2000\n",
                "nvs,data,nvs,0x9000,0x6000\notadata,data,ota,0x10000,0x2000\n"
                "ota_0,app,ota_0,0x20000,0x80000\nota_1,app,ota_1,0xa0000,0x100000\n",
            ):
                (root / "partitions.ota.csv").write_text(table)
                with self.assertRaisesRegex(services.ServiceError, "equal"):
                    self.generated(self.base(ota_manager=True), root)

    def test_crowpanel_defaults_use_16mib_and_preserve_board_ngram(self):
        for target, board, width, height, offset in (("esp32p4", "crowpanel_p4", 1024, 600, 0x210000),
                                                    ("esp32s3", "crowpanel_advance_7_s3", 800, 480, 0x810000)):
            doc = self.base(ota_manager=True)
            doc["wifi"]["enabled"] = False
            doc["espos"]["profile"] = "full"
            doc["lvgl"] = {"enabled": True, "board": board, "width": width, "height": height}
            value = config.validate(doc, target=target)
            result = services.outputs(value, ROOT, ROOT / "build/test-generated")
            parts = services.parse_partitions(result["partitions.services.generated.csv"], 16 * 1048576)
            self.assertEqual(next(part.offset for part in parts if part.name == "ngram"), offset)
            self.assertIn("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y", result["sdkconfig.services.defaults"])

    def test_no_selected_layout_emits_no_csv_or_flash_override(self):
        result = self.generated(self.base())
        self.assertNotIn("partitions.services.generated.csv", result)
        self.assertNotIn("CONFIG_ESPTOOLPY_FLASHSIZE", result["sdkconfig.services.defaults"])

    def test_existing_coredump_is_preserved_and_generated_ota_is_idempotent(self):
        doc = self.base(ota_manager=True, diagnostics=True)
        doc["services"] = {"diagnostics": {"core_dump": True}}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            first = self.generated(doc, root)
            (root / "partitions.ota.csv").write_text(first["partitions.services.generated.csv"])
            second = self.generated(doc, root)
            self.assertEqual(first["partitions.services.generated.csv"], second["partitions.services.generated.csv"])
            parts = services.parse_partitions(second["partitions.services.generated.csv"], 4 * 1048576)
            self.assertEqual(sum(part.name == "coredump" for part in parts), 1)

    def test_selected_bad_custom_table_cannot_fall_back_to_a_different_layout(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "sdkconfig.project.defaults").write_text('CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="missing.csv"\n')
            (root / "partitions.ota.csv").write_text(services._MINIMAL_PARTITIONS)
            with self.assertRaisesRegex(services.ServiceError, "Cannot read"):
                self.generated(self.base(ota_manager=True), root)

    @unittest.skipUnless(os.environ.get("IDF_PATH"), "set IDF_PATH for native SDK partition validation")
    def test_layouts_are_accepted_by_the_real_sdk_partition_generator(self):
        tool = Path(os.environ["IDF_PATH"]) / "components/partition_table/gen_esp32part.py"
        self.assertTrue(tool.is_file())
        documents = []
        for full in (False, True):
            for fat in (False, True):
                doc = self.base(ota_manager=True, diagnostics=True, fat_filesystem=fat)
                doc["espos"]["profile"] = "full" if full else "minimal"
                doc["services"] = {"diagnostics": {"core_dump": True}}
                if fat:
                    doc["fat_filesystem"] = {"backend": "internal_flash"}
                documents.append(doc)
        diag = self.base(diagnostics=True)
        diag["services"] = {"diagnostics": {"core_dump": True}}
        documents.append(diag)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for index, doc in enumerate(documents):
                artifacts = self.generated(doc)
                csv_path = root / f"case-{index}.csv"
                csv_path.write_text(artifacts["partitions.services.generated.csv"])
                result = subprocess.run([sys.executable, str(tool), "--flash-size", "4MB",
                                         str(csv_path), str(root / f"case-{index}.bin")],
                                        capture_output=True, text=True, timeout=15)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

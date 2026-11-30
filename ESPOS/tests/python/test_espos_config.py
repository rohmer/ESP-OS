"""Focused tests for validation and incremental configuration generation."""

from copy import deepcopy
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import uuid

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))
import espos_config


class ConfigurationTests(unittest.TestCase):
    def test_trace_defaults_and_minimal_configuration(self):
        base = {"espos": {"name": "trace-node", "profile": "minimal"}}
        default = espos_config.validate(base)
        self.assertFalse(default.trace_enabled)
        self.assertFalse(default.trace_stream)
        self.assertEqual(default.trace_buffer_events, 1024)
        base["trace"] = {"enabled": True, "stream": True, "buffer_events": 512}
        config = espos_config.validate(base)
        cmake = espos_config.cmake_source(config)
        self.assertFalse(config.wifi_enabled)
        self.assertIn("set(ESPOS_USE_TRACE ON)", cmake)
        self.assertIn("set(ESPOS_TRACE_STREAM ON)", cmake)
        self.assertIn("set(ESPOS_TRACE_BUFFER_EVENTS 512)", cmake)
        base["trace"]["enabled"] = False
        self.assertFalse(espos_config.validate(base).trace_stream)

    def test_trace_rejects_invalid_settings(self):
        for trace in (None, [], {"unknown": True}, {"enabled": 1}, {"stream": "true"},
                      {"buffer_events": True}, {"buffer_events": 127}, {"buffer_events": 4097}):
            with self.subTest(trace=trace), self.assertRaises(espos_config.ConfigError):
                espos_config.validate({"espos": {"name": "trace-node"}, "trace": trace})

    def setUp(self):
        self.document = {
            "espos": {"name": "test-node"},
            "i2c": [{"id": "qwiic", "sda": 8, "scl": 9}],
            "drivers": [
                {"platform": "bme680", "id": "environment", "i2c_id": "qwiic"},
                {"platform": "sht4x", "id": "climate", "i2c_id": "qwiic"},
            ],
        }

    def test_library_defaults_preserve_grasp_and_allow_minimal_without_wifi(self):
        document = {"espos": {"name": "library-node", "profile": "minimal"}}
        baseline = espos_config.validate(document)
        for key in espos_config.CORE_LIBRARIES:
            expected = key == "grasp"
            self.assertEqual(getattr(baseline, key), expected)
            self.assertIn(f"set(ESPOS_USE_{key.upper()} {'ON' if expected else 'OFF'})", espos_config.cmake_source(baseline))
        document["libraries"] = {key: True for key in espos_config.CORE_LIBRARIES}
        config = espos_config.validate(document)
        self.assertFalse(config.wifi_enabled)
        self.assertEqual(config.profile, "minimal")
        for key in espos_config.CORE_LIBRARIES:
            self.assertTrue(getattr(config, key))
            self.assertIn(f"set(ESPOS_USE_{key.upper()} ON)", espos_config.cmake_source(config))

    def test_application_library_toggles_and_required_dependencies(self):
        for profile in ("minimal", "full"):
            document = {"espos": {"name": "library-node", "profile": profile},
                        "libraries": {key: False for key in espos_config.CORE_LIBRARIES}}
            config = espos_config.validate(document)
            self.assertEqual(config.task_scheduler, profile == "full")
            self.assertFalse(config.grasp)
            self.assertFalse(config.vault)
            self.assertFalse(config.amqp)
            self.assertFalse(config.coap)
            self.assertFalse(config.dds)
            self.assertFalse(config.lwm2m)
            self.assertFalse(config.websocket)
            self.assertFalse(config.esphome_api)
            self.assertFalse(config.fat_filesystem)
            # Each optional consumer includes its actual allocator dependency,
            # but never switches on Wi-Fi or the other consumer library.
            for selected in ("vault", "amqp", "coap", "dds", "lwm2m", "websocket", "esphome_api"):
                with self.subTest(profile=profile, selected=selected):
                    updated = deepcopy(document)
                    updated["libraries"][selected] = True
                    effective = espos_config.validate(updated)
                    self.assertTrue(getattr(effective, selected))
                    self.assertTrue(effective.grasp)
                    self.assertEqual(effective.wifi_enabled, profile == "full")
                    for other in ("vault", "amqp", "coap", "dds", "lwm2m", "websocket", "esphome_api"):
                        self.assertEqual(getattr(effective, other), selected == other)
        document = {"espos": {"name": "display-node", "profile": "full"},
                    "libraries": {"grasp": False}, "lvgl": {"enabled": True}}
        self.assertTrue(espos_config.validate(document).grasp)

    def test_discovery_libraries_resolve_only_actual_dependencies(self):
        for profile in ("minimal", "full"):
            for selected in ({"ddns": True}, {"upnp": True}, {"ddns": True, "upnp": True}):
                with self.subTest(profile=profile, selected=selected):
                    config = espos_config.validate({"espos": {"name": "discovery-node", "profile": profile},
                        "wifi": {"enabled": False}, "libraries": {"grasp": False, **selected}})
                    self.assertEqual(config.ddns, selected.get("ddns", False))
                    self.assertEqual(config.upnp, selected.get("upnp", False))
                    self.assertEqual(config.grasp, selected.get("upnp", False))
                    self.assertFalse(config.wifi_enabled)
                    cmake = espos_config.cmake_source(config)
                    for key in ("ddns", "upnp"):
                        self.assertIn(f"set(ESPOS_USE_{key.upper()} {'ON' if selected.get(key, False) else 'OFF'})", cmake)

    def test_optional_task_scheduler_can_be_added_to_minimal_profile(self):
        document = {"espos": {"name": "task-node", "profile": "minimal"},
                    "libraries": {"task_scheduler": True, "grasp": False}}
        config = espos_config.validate(document)
        self.assertTrue(config.task_scheduler)
        self.assertFalse(config.grasp)
        self.assertFalse(config.wifi_enabled)
        cmake = espos_config.cmake_source(config)
        self.assertIn("set(ESPOS_USE_TASK_SCHEDULER ON)", cmake)
        self.assertIn("set(ESPOS_USE_GRASP OFF)", cmake)

    def test_application_library_regeneration_replaces_every_flag(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for selected in (True, False, True):
                document = {"espos": {"name": "toggle-node", "profile": "minimal"},
                            "libraries": {key: selected for key in espos_config.CORE_LIBRARIES}}
                espos_config.generate(espos_config.validate(document), output)
                cmake = (output / "espos_components.cmake").read_text()
                for key in ("task_scheduler", "grasp", "vault", "amqp", "coap", "dds", "lwm2m", "websocket", "esphome_api", "fat_filesystem"):
                    self.assertIn(f"set(ESPOS_USE_{key.upper()} {'ON' if selected else 'OFF'})", cmake)
                    self.assertEqual(cmake.count(f"set(ESPOS_USE_{key.upper()} "), 1)

    def test_fat_filesystem_uses_sdk_without_implicit_memory_or_network_libraries(self):
        for profile in ("minimal", "full"):
            document = {"espos": {"name": "storage-node", "profile": profile},
                        "wifi": {"enabled": False},
                        "libraries": {key: False for key in espos_config.CORE_LIBRARIES}}
            document["libraries"]["fat_filesystem"] = True
            config = espos_config.validate(document)
            self.assertTrue(config.fat_filesystem)
            self.assertFalse(config.grasp)
            self.assertFalse(config.wifi_enabled)
            for key in ("vault", "amqp", "coap", "dds", "lwm2m", "websocket", "esphome_api"):
                self.assertFalse(getattr(config, key))
            cmake = espos_config.cmake_source(config)
            self.assertIn("set(ESPOS_USE_FAT_FILESYSTEM ON)", cmake)
            self.assertIn("set(ESPOS_USE_GRASP OFF)", cmake)

    def test_mqtt_agent_resolves_only_its_mqtt_dependency(self):
        self.document["libraries"] = {"core_mqtt_agent": True, "core_mqtt": False}
        config = espos_config.validate(self.document)
        self.assertTrue(config.core_mqtt_agent)
        self.assertTrue(config.core_mqtt)
        for key in ("core_sntp", "core_json", "core_pkcs11"):
            self.assertFalse(getattr(config, key))

    def test_library_configuration_rejects_unknown_keys_and_non_booleans(self):
        for value in (None, [], "coreJSON"):
            with self.subTest(value=value), self.assertRaisesRegex(espos_config.ConfigError, "libraries must be a mapping"):
                espos_config.validate({"espos": {"name": "test"}, "libraries": value})
        with self.assertRaisesRegex(espos_config.ConfigError, "unknown key"):
            espos_config.validate({"espos": {"name": "test"}, "libraries": {"unknown": True}})
        for key in espos_config.CORE_LIBRARIES:
            for value in (None, 0, 1, "true", [], {}):
                with self.subTest(key=key, value=value), self.assertRaisesRegex(espos_config.ConfigError, f"libraries.{key} must be true or false"):
                    espos_config.validate({"espos": {"name": "test"}, "libraries": {key: value}})

    def test_selected_drivers_control_generated_startup_and_sources(self):
        config = espos_config.validate(self.document)
        source = espos_config.cpp_source(config)
        cmake = espos_config.cmake_source(config)
        self.assertEqual(config.profile, "full")
        self.assertTrue(config.wifi_enabled)
        self.assertIn("set(ESPOS_PROFILE full)", cmake)
        self.assertIn('detail::create_i2c_bus("qwiic", 8, 9, 100000, true)', source)
        self.assertIn('detail::add_i2c_driver<Bme680Driver>("environment"', source)
        self.assertIn('detail::add_i2c_driver<Sht4xDriver>("climate"', source)
        self.assertNotIn("SparkFunGnssDriver", source)
        self.assertIn("Bme680Driver.cpp", cmake)
        self.assertIn("Sht4xDriver.cpp", cmake)
        self.assertNotIn("SparkFunGnssDriver.cpp", cmake)
        self.assertIn("set(ESPOS_USE_SPARKFUN_GNSS OFF)", cmake)
        self.assertIn("set(ESPOS_USE_BME680 ON)", cmake)
        self.assertIn("set(ESPOS_USE_LVGL OFF)", cmake)
        for platform in espos_config.PLATFORMS.values():
            self.assertTrue(platform.source.is_file(), platform.source)
            self.assertIn("components/Drivers/", platform.source.as_posix())

    def test_explicit_full_profile_preserves_existing_generated_driver_code(self):
        legacy = espos_config.validate(self.document)
        self.document["espos"]["profile"] = "full"
        explicit = espos_config.validate(self.document)
        self.assertEqual(legacy, explicit)
        self.assertEqual(espos_config.cpp_source(legacy), espos_config.cpp_source(explicit))
        self.assertEqual(espos_config.cmake_source(legacy), espos_config.cmake_source(explicit))

    def test_configured_startup_propagates_bus_and_sensor_errors_before_readiness(self):
        source = espos_config.cpp_source(espos_config.validate(self.document))
        self.assertIn("esp_err_t initialize_configured_drivers_checked()", source)
        self.assertIn("static const esp_err_t result = []() -> esp_err_t", source)
        self.assertIn("if (bus_qwiic.status != ESP_OK) return bus_qwiic.status;", source)
        self.assertIn("if (driver_status_0 != ESP_OK) return driver_status_0;", source)
        self.assertIn("if (driver_status_1 != ESP_OK) return driver_status_1;", source)
        self.assertLess(source.index("if (bus_qwiic.status"), source.index("add_i2c_driver<Bme680Driver>"))
        self.assertLess(source.index("if (driver_status_0"), source.index("add_i2c_driver<Sht4xDriver>"))
        self.assertIn("detail::publish_configured_drivers_status(result);", source)
        self.assertIn("void initialize_configured_drivers() { (void)initialize_configured_drivers_checked(); }", source)

    def test_minimal_profile_generates_no_driver_or_display_selection(self):
        document = {"espos": {"name": "minimal-node", "profile": "minimal"}}
        config = espos_config.validate(document)
        self.assertEqual(config.profile, "minimal")
        self.assertEqual(config.buses, ())
        self.assertEqual(config.drivers, ())
        self.assertFalse(config.lvgl_enabled)
        self.assertFalse(config.wifi_enabled)
        cmake = espos_config.cmake_source(config)
        self.assertIn("set(ESPOS_PROFILE minimal)", cmake)
        self.assertIn("set(ESPOS_USE_LVGL OFF)", cmake)
        self.assertIn("set(ESPOS_USE_WIFI OFF)", cmake)
        self.assertNotIn("Driver.cpp", cmake)
        self.assertNotIn("detail::create_i2c_bus(", espos_config.cpp_source(config))
        self.assertNotIn("detail::add_i2c_driver<", espos_config.cpp_source(config))

    def test_minimal_profile_allows_explicit_empty_inventory_and_disabled_lvgl(self):
        config = espos_config.validate({
            "espos": {"name": "minimal-node", "profile": "minimal"},
            "i2c": [], "drivers": [], "lvgl": {"enabled": False},
        })
        self.assertEqual(config.profile, "minimal")

    def test_profile_rejects_wrong_types_and_unknown_names(self):
        for profile in (None, True, False, 1, [], {}, "", "tiny", "Minimal"):
            with self.subTest(profile=profile):
                self.document["espos"]["profile"] = profile
                with self.assertRaisesRegex(espos_config.ConfigError, "espos.profile must be 'minimal' or 'full'"):
                    espos_config.validate(self.document)

    def test_minimal_profile_rejects_full_feature_requests(self):
        for feature, value, message in (
            ("lvgl", {"enabled": True}, "lvgl.enabled requires espos.profile: full"),
            ("i2c", [{"id": "bus", "sda": 8, "scl": 9}], "i2c requires espos.profile: full"),
            ("drivers", [{"platform": "sht4x"}], "drivers requires espos.profile: full"),
        ):
            with self.subTest(feature=feature):
                document = {"espos": {"name": "minimal-node", "profile": "minimal"}, feature: value}
                with self.assertRaisesRegex(espos_config.ConfigError, message):
                    espos_config.validate(document)

    def test_minimal_profile_still_validates_inventory_and_lvgl_types(self):
        for feature, value, message in (
            ("i2c", None, "i2c must be a list"),
            ("drivers", {}, "drivers must be a list"),
            ("lvgl", {"enabled": "false"}, "lvgl.enabled must be true or false"),
        ):
            with self.subTest(feature=feature):
                document = {"espos": {"name": "minimal-node", "profile": "minimal"}, feature: value}
                with self.assertRaisesRegex(espos_config.ConfigError, message):
                    espos_config.validate(document)

    def test_minimal_example_cli_validates_and_generates_profile(self):
        example = Path(espos_config.__file__).resolve().parents[2] / "examples" / "freertos-minimal.yaml"
        with tempfile.TemporaryDirectory() as directory:
            for command in ("validate", "generate"):
                arguments = [sys.executable, espos_config.__file__, command, str(example)]
                if command == "generate":
                    arguments.extend(["--output-dir", directory])
                process = subprocess.run(arguments, capture_output=True, text=True)
                self.assertEqual(process.returncode, 0, process.stderr)
            self.assertIn("set(ESPOS_PROFILE minimal)", (Path(directory) / "espos_components.cmake").read_text())

    def test_lvgl_toggle_updates_generated_component_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for enabled, flag in ((True, "ON"), (False, "OFF")):
                with self.subTest(enabled=enabled):
                    self.document["lvgl"] = {"enabled": enabled}
                    config = espos_config.validate(self.document)
                    self.assertIs(config.lvgl_enabled, enabled)
                    espos_config.generate(config, output)
                    cmake = (output / "espos_components.cmake").read_text()
                    self.assertIn(f"set(ESPOS_USE_LVGL {flag})", cmake)

    def test_wifi_defaults_follow_profile_and_empty_mapping_inherits_default(self):
        for profile, expected in ((None, True), ("full", True), ("minimal", False)):
            for include_empty_wifi in (False, True):
                with self.subTest(profile=profile, empty_wifi=include_empty_wifi):
                    document = {"espos": {"name": "wifi-node"}}
                    if profile is not None:
                        document["espos"]["profile"] = profile
                    if include_empty_wifi:
                        document["wifi"] = {}
                    config = espos_config.validate(document)
                    self.assertIs(config.wifi_enabled, expected)
                    self.assertIn(f"set(ESPOS_USE_WIFI {'ON' if expected else 'OFF'})",
                                  espos_config.cmake_source(config))

    def test_wifi_can_be_enabled_or_disabled_in_either_profile(self):
        for profile in ("minimal", "full"):
            for enabled in (True, False):
                with self.subTest(profile=profile, enabled=enabled):
                    config = espos_config.validate({
                        "espos": {"name": "wifi-node", "profile": profile},
                        "wifi": {"enabled": enabled},
                    })
                    self.assertIs(config.wifi_enabled, enabled)
                    self.assertEqual(config.profile, profile)
                    self.assertFalse(config.lvgl_enabled)
                    self.assertEqual(config.drivers, ())

    def test_wifi_rejects_invalid_block_and_enabled_values(self):
        for section, message in (
            (None, "wifi must be a mapping"),
            (True, "wifi must be a mapping"),
            ([], "wifi must be a mapping"),
            ("true", "wifi must be a mapping"),
            ({"enable": True}, "wifi: unknown key 'enable'"),
            ({"ssid": "example"}, "wifi: unknown key 'ssid'"),
            ({"enabled": None}, r"wifi\.enabled must be true or false"),
            ({"enabled": "true"}, r"wifi\.enabled must be true or false"),
            ({"enabled": 1}, r"wifi\.enabled must be true or false"),
            ({"enabled": 0}, r"wifi\.enabled must be true or false"),
            ({"enabled": []}, r"wifi\.enabled must be true or false"),
        ):
            with self.subTest(section=section):
                document = {"espos": {"name": "wifi-node"}, "wifi": section}
                with self.assertRaisesRegex(espos_config.ConfigError, message):
                    espos_config.validate(document)

    def test_wifi_toggle_replaces_generated_selection_without_changing_drivers(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            sources = []
            for enabled, flag in ((True, "ON"), (False, "OFF"), (True, "ON")):
                self.document["wifi"] = {"enabled": enabled}
                espos_config.generate(espos_config.validate(self.document), output)
                cmake = (output / "espos_components.cmake").read_text()
                self.assertIn(f"set(ESPOS_USE_WIFI {flag})", cmake)
                self.assertEqual(cmake.count("set(ESPOS_USE_WIFI "), 1)
                sources.append((output / "espos_config.cpp").read_bytes())
            self.assertEqual(sources[0], sources[1])
            self.assertEqual(sources[1], sources[2])

    def test_minimal_wifi_example_cli_validates_and_generates_selection(self):
        example = Path(espos_config.__file__).resolve().parents[2] / "examples" / "freertos-wifi.yaml"
        config = espos_config.load_configuration(example)
        self.assertEqual(config.profile, "minimal")
        self.assertTrue(config.wifi_enabled)
        with tempfile.TemporaryDirectory() as directory:
            for command in ("validate", "generate"):
                arguments = [sys.executable, espos_config.__file__, command, str(example)]
                if command == "generate":
                    arguments.extend(["--output-dir", directory])
                process = subprocess.run(arguments, capture_output=True, text=True)
                self.assertEqual(process.returncode, 0, process.stderr)
            generated = (Path(directory) / "espos_components.cmake").read_text()
            self.assertIn("set(ESPOS_PROFILE minimal)", generated)
            self.assertIn("set(ESPOS_USE_WIFI ON)", generated)

    def test_lvgl_rejects_invalid_settings(self):
        for section, message in (
            (True, "lvgl must be a mapping"),
            ({"enable": True}, "lvgl: unknown key 'enable'"),
            ({"enabled": "true"}, r"lvgl\.enabled must be true or false"),
            ({"enabled": 1}, r"lvgl\.enabled must be true or false"),
        ):
            with self.subTest(section=section):
                self.document["lvgl"] = section
                with self.assertRaisesRegex(espos_config.ConfigError, message):
                    espos_config.validate(self.document)

    def test_default_uuid_survives_driver_order_and_address_changes(self):
        first = espos_config.validate(self.document)
        changed = deepcopy(self.document)
        changed["drivers"].reverse()
        changed["drivers"][1]["address"] = 0x76
        second = espos_config.validate(changed)
        self.assertEqual(
            {driver.id: driver.uuid for driver in first.drivers},
            {driver.id: driver.uuid for driver in second.drivers},
        )

    def test_explicit_uuid_is_preserved_and_duplicates_are_rejected(self):
        identity = "0dff2278-688b-4fc2-b5ac-c22484a23731"
        self.document["drivers"][0]["uuid"] = identity
        config = espos_config.validate(self.document)
        self.assertEqual(config.drivers[0].uuid, uuid.UUID(identity))
        self.document["drivers"][1]["uuid"] = identity.replace("-", "")
        with self.assertRaisesRegex(espos_config.ConfigError, "uuid duplicates"):
            espos_config.validate(self.document)

    def test_unknown_bus_and_shared_bus_address_are_rejected(self):
        self.document["drivers"][0]["i2c_id"] = "missing"
        with self.assertRaisesRegex(espos_config.ConfigError, "unknown bus"):
            espos_config.validate(self.document)
        self.document["drivers"][0]["i2c_id"] = "qwiic"
        self.document["drivers"][1]["address"] = 0x77
        with self.assertRaisesRegex(espos_config.ConfigError, "address duplicates"):
            espos_config.validate(self.document)

    def test_bus_pins_cannot_overlap_or_use_unavailable_gpio(self):
        self.document["i2c"].append({"id": "other", "sda": 8, "scl": 10})
        with self.assertRaisesRegex(espos_config.ConfigError, "already used"):
            espos_config.validate(self.document)
        self.document["i2c"].pop()
        for pin in (22, 46):
            with self.subTest(pin=pin):
                self.document["i2c"][0]["sda"] = pin
                with self.assertRaises(espos_config.ConfigError):
                    espos_config.validate(self.document)

    def test_boolean_values_are_rejected_for_integer_fields(self):
        for section, field in (("i2c", "sda"), ("i2c", "frequency"), ("drivers", "address")):
            with self.subTest(section=section, field=field):
                document = deepcopy(self.document)
                document[section][0][field] = True
                with self.assertRaises(espos_config.ConfigError):
                    espos_config.validate(document)

    def test_duplicate_yaml_keys_report_an_error(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "duplicate.yaml"
            path.write_text("espos:\n  name: first\n  name: second\n", encoding="utf-8")
            with self.assertRaisesRegex(yaml.YAMLError, "duplicate key"):
                espos_config.load_configuration(path)

    def test_unknown_keys_and_duplicate_ids_are_rejected(self):
        self.document["i2c"][0]["frequncy"] = 100000
        with self.assertRaisesRegex(espos_config.ConfigError, "unknown key"):
            espos_config.validate(self.document)
        del self.document["i2c"][0]["frequncy"]
        self.document["drivers"][0]["id"] = "qwiic"
        with self.assertRaisesRegex(espos_config.ConfigError, "id duplicates"):
            espos_config.validate(self.document)

    def test_unchanged_generation_keeps_output_timestamps(self):
        config = espos_config.validate(self.document)
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            espos_config.generate(config, output)
            for file in output.iterdir():
                os.utime(file, ns=(1_000_000_000, 1_000_000_000))
            before = {file.name: file.stat().st_mtime_ns for file in output.iterdir()}
            espos_config.generate(config, output)
            self.assertEqual(before, {file.name: file.stat().st_mtime_ns for file in output.iterdir()})

    def test_removed_components_disappear_from_both_generated_files(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            espos_config.generate(espos_config.validate(self.document), output)
            self.document["drivers"] = [self.document["drivers"][1]]
            espos_config.generate(espos_config.validate(self.document), output)
            source = (output / "espos_config.cpp").read_text()
            cmake = (output / "espos_components.cmake").read_text()
            self.assertNotIn("Bme680Driver", source)
            self.assertNotIn("Bme680Driver.cpp", cmake)
            self.assertIn("Sht4xDriver.cpp", cmake)
            self.assertIn("set(ESPOS_USE_BME680 OFF)", cmake)

    def test_invalid_cli_input_preserves_existing_generated_files(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "generated"
            espos_config.generate(espos_config.validate(self.document), output)
            before = {file.name: file.read_bytes() for file in output.iterdir()}
            invalid = Path(directory) / "invalid.yaml"
            invalid.write_text("espos: {name: test-node}\ndrivers: [{platform: unknown}]\n", encoding="utf-8")
            process = subprocess.run(
                [sys.executable, espos_config.__file__, "generate", str(invalid), "--output-dir", str(output)],
                capture_output=True, text=True,
            )
            self.assertNotEqual(process.returncode, 0)
            self.assertEqual(before, {file.name: file.read_bytes() for file in output.iterdir()})


if __name__ == "__main__":
    unittest.main()

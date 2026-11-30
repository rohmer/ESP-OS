"""Resolve CrowPanel memory defaults with the installed ESP-IDF Kconfig solver.

Set ESPOS_KCONFIG_ENV to config.env from a configured native ESP32-S3 project.
Use that SDK's Python environment; the tests only write temporary files.
"""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
PRESET = ROOT / "sdkconfig.crowpanel-advance7.defaults"
sys.path.insert(0, str(ROOT / "tools/python"))
import espos_config


class CrowPanelSdkDefaultsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        env_path = os.environ.get("ESPOS_KCONFIG_ENV")
        if not env_path:
            raise unittest.SkipTest("Set ESPOS_KCONFIG_ENV to a native ESP32-S3 build/config.env")
        cls.context = json.loads(Path(env_path).read_text(encoding="utf-8"))
        if cls.context.get("IDF_TARGET") != "esp32s3":
            raise unittest.SkipTest("CrowPanel preset requires ESP32-S3 Kconfig context")
        cls.kconfig = Path(cls.context["IDF_PATH"]) / "Kconfig"

    def resolve(self, wifi):
        with tempfile.TemporaryDirectory(prefix="crowpanel-kconfig-") as directory:
            work = Path(directory)
            env = dict(self.context)
            if not wifi:
                # A project without esp_wifi does not register its Kconfig.
                # Keep every other SDK dependency from the real configure.
                components = [p for p in env["COMPONENT_KCONFIGS"].split(";")
                              if not p.replace("\\", "/").endswith("/esp_wifi/Kconfig")]
                env["COMPONENT_KCONFIGS"] = ";".join(components)
                source = work / "kconfigs.in"
                source.write_text("".join(f'source "{p}"\n' for p in components), encoding="utf-8")
                env["COMPONENT_KCONFIGS_SOURCE_FILE"] = source.as_posix()
            environment = work / "environment.json"
            environment.write_text(json.dumps(env), encoding="utf-8")
            trace = work / "trace.defaults"
            trace.write_text("CONFIG_ESPOS_TRACE_ENABLE=y\nCONFIG_ESPOS_TRACE_BUFFER_EVENTS=1024\n", encoding="utf-8")
            output = work / "sdkconfig.json"
            before = hashlib.sha256(PRESET.read_bytes()).hexdigest()
            result = subprocess.run([
                sys.executable, "-m", "kconfgen", "--kconfig", str(self.kconfig),
                "--config", str(work / "sdkconfig"), "--defaults", str(PRESET),
                "--defaults", str(trace), "--env-file", str(environment),
                "--list-separator", "semicolon", "--output", "json", str(output),
            ], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(hashlib.sha256(PRESET.read_bytes()).hexdigest(), before)
            return json.loads(output.read_text(encoding="utf-8"))

    def assert_memory_policy(self, config):
        self.assertEqual(config["ESP_DEFAULT_CPU_FREQ_MHZ"], 240)
        self.assertTrue(config["COMPILER_OPTIMIZATION_PERF"])
        self.assertFalse(config.get("COMPILER_OPTIMIZATION_DEBUG", False))
        self.assertTrue(config["SPIRAM_MODE_OCT"])
        self.assertEqual(config["SPIRAM_MALLOC_ALWAYSINTERNAL"], 1024)
        self.assertEqual(config["SPIRAM_MALLOC_RESERVE_INTERNAL"], 32768)
        self.assertTrue(config["SPIRAM_TRY_ALLOCATE_WIFI_LWIP"])
        self.assertEqual(config["ESPOS_TRACE_BUFFER_EVENTS"], 1024)
        self.assertEqual(config["ESPTOOLPY_FLASHSIZE"], "16MB")

    def test_wifi_sdk_choices_retain_dma_buffers_and_trace_history(self):
        config = self.resolve(wifi=True)
        self.assert_memory_policy(config)
        self.assertTrue(config["ESP_WIFI_ENABLED"])
        self.assertTrue(config["ESP_WIFI_STATIC_TX_BUFFER"])
        self.assertFalse(config.get("ESP_WIFI_DYNAMIC_TX_BUFFER", False))
        self.assertEqual(config["ESP_WIFI_STATIC_RX_BUFFER_NUM"], 10)
        self.assertEqual(config["ESP_WIFI_STATIC_TX_BUFFER_NUM"], 6)
        self.assertEqual(config["ESP_WIFI_RX_BA_WIN"], 6)

    def test_without_wifi_component_memory_policy_does_not_enable_service(self):
        config = self.resolve(wifi=False)
        self.assert_memory_policy(config)
        self.assertFalse(config.get("ESP_WIFI_ENABLED", False))
        document = {"espos": {"name": "crowpanel-headless-network", "profile": "full"},
                    "lvgl": {"enabled": True, "board": "crowpanel_advance_7_s3"},
                    "wifi": {"enabled": False}}
        selected = espos_config.validate(document, "esp32s3")
        self.assertFalse(selected.wifi_enabled)
        self.assertIn("set(ESPOS_USE_WIFI OFF)", espos_config.cmake_source(selected))


if __name__ == "__main__":
    unittest.main()

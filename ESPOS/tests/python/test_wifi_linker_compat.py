"""Exercise real CMake Wi-Fi fragment selection across SDK ownership changes."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
COMPONENT_CMAKE = ROOT / "third_party/wifi/components/esp_wifi/CMakeLists.txt"
WIFI_FRAGMENT = ROOT / "third_party/wifi/components/esp_wifi/linker.lf"
MAPPING = """[mapping:esp_timer_wifi_pm]
archive: libesp_timer.a
entries:
    if ESP_WIFI_SLP_IRAM_OPT = y && IDF_TARGET_ESP32 = y:
        esp_timer:timer_task (noflash)
        esp_timer:timer_process_alarm (noflash)"""


class WifiLinkerCompatibilityTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="wifi-linker-")
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.timer = self.directory / "timer.lf"
        self.wifi = self.directory / "wifi.lf"
        self.original = WIFI_FRAGMENT.read_bytes()
        self.wifi.write_bytes(self.original)
        # Execute the actual component helper, without requiring an IDF build
        # just to cover SDK ownership and preservation failure cases.
        cmake_source = COMPONENT_CMAKE.read_text(encoding="utf-8")
        helper_source = cmake_source.split("# ESPOS_WIFI_LINKER_COMPAT_BEGIN\n", 1)[1].split(
            "# ESPOS_WIFI_LINKER_COMPAT_END", 1)[0]
        self.helper = self.directory / "compat.cmake"
        self.helper.write_text(helper_source, encoding="utf-8")
        self.cmake = os.environ.get("CMAKE_COMMAND") or shutil.which("cmake")
        if not self.cmake:
            self.skipTest("CMake is required")

    def invoke(self, expected=0):
        script = self.directory / "check.cmake"
        script.write_text(
            f'include("{self.helper.as_posix()}")\n'
            f'espos_wifi_linker_compat("{self.wifi.as_posix()}" "{self.timer.as_posix()}" '
            f'"{(self.directory / "generated").as_posix()}" fragment)\n'
            f'file(WRITE "{(self.directory / "selected.txt").as_posix()}" "${{fragment}}")\n',
            encoding="utf-8")
        result = subprocess.run([self.cmake, "-P", str(script)], capture_output=True, text=True)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        self.assertEqual(self.wifi.read_bytes(), self.original)
        if expected:
            return result
        return Path((self.directory / "selected.txt").read_text(encoding="utf-8"))

    def test_610_missing_sdk_fragment_preserves_original(self):
        self.assertEqual(self.invoke(), self.wifi)
        self.assertFalse((self.directory / "generated").exists())

    def test_610_sdk_fragment_without_timer_mapping_preserves_original(self):
        self.timer.write_text("[mapping:other]\narchive: libother.a\nentries:\n    * (noflash)\n", encoding="utf-8")
        self.assertEqual(self.invoke(), self.wifi)

    def test_611_removes_only_duplicate_and_preserves_inputs(self):
        self.timer.write_text(MAPPING + "\n", encoding="utf-8")
        timer_before = self.timer.read_bytes()
        selected = self.invoke()
        self.assertEqual(selected.name, "espos_wifi_linker.lf")
        self.assertEqual(selected.read_text(encoding="utf-8"), self.original.decode().replace(MAPPING, ""))
        self.assertEqual(self.timer.read_bytes(), timer_before)
        first_modified = selected.stat().st_mtime_ns
        self.assertEqual(self.invoke(), selected)
        self.assertEqual(selected.stat().st_mtime_ns, first_modified)

    def test_crlf_sdk_mapping_and_following_fragment(self):
        self.timer.write_bytes((MAPPING + "\n\n[mapping:after]\narchive: libafter.a\nentries:\n    * (noflash)\n").replace("\n", "\r\n").encode())
        self.assertNotIn("[mapping:esp_timer_wifi_pm]", self.invoke().read_text(encoding="utf-8"))

    def test_new_baseline_without_duplicate_preserves_original(self):
        self.original = self.original.decode().replace(MAPPING, "").encode()
        self.wifi.write_bytes(self.original)
        self.timer.write_text(MAPPING, encoding="utf-8")
        self.assertEqual(self.invoke(), self.wifi)
        self.assertFalse((self.directory / "generated").exists())

    def test_different_mapping_is_rejected_without_output(self):
        self.timer.write_text(MAPPING.replace("IDF_TARGET_ESP32 = y", "IDF_TARGET_ESP32S3 = y"), encoding="utf-8")
        result = self.invoke(expected=1)
        self.assertIn("different esp_timer_wifi_pm mappings", result.stderr)
        self.assertFalse((self.directory / "generated").exists())


if __name__ == "__main__":
    unittest.main()

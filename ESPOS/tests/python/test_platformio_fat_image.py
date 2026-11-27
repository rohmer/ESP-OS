"""PlatformIO bridge tests; SDK FAT image bytes are tested separately in QEMU."""
from pathlib import Path
import importlib.util
import json
import subprocess
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "platformio" / "fat_image.py"
SPEC = importlib.util.spec_from_file_location("espos_platformio_fat_image", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class FakeEnvironment(dict):
    def __init__(self, build):
        super().__init__(ENV={"IDF_TOOLS_PATH": "outside", "PATH": "test-path"}, FLASH_EXTRA_IMAGES=[])
        self.build = build
        self.clean = False

    def GetOption(self, name):
        return self.clean

    def subst(self, value):
        return str(self.build) if value == "$BUILD_DIR" else value

    def PioPlatform(self):
        return self

    def get_package_dir(self, name):
        return str(self.build / "packages" / name)

    def Append(self, **values):
        for key, value in values.items():
            self[key].extend(value)


class FatImageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="fat-pio-")
        self.addCleanup(self.temporary.cleanup)
        self.build = Path(self.temporary.name).resolve()
        self.env = FakeEnvironment(self.build)
        (self.build / "generated").mkdir()
        self.content = self.build / "host content"
        self.content.mkdir()
        self.descriptor = self.build / "generated" / "espos_fat_image.json"
        self.descriptor.write_text(json.dumps({"partition_label": "storage", "partition_size_bytes": 65536,
                                               "content_directory": str(self.content)}), encoding="utf-8")
        self.manifest = self.build / "flasher_args.json"
        self.manifest.write_text(json.dumps({"flash_files": {"0x110000": "storage.bin"}}), encoding="utf-8")
        (self.build / "CMakeCache.txt").write_text("PYTHON:UNINITIALIZED=sdk-python\n", encoding="utf-8")
        self.calls = []

    def run_image(self, command, **kwargs):
        self.calls.append((command, kwargs))
        if "--build" in command:
            (self.build / "storage.bin").write_bytes(bytes(65536))
        return subprocess.CompletedProcess(command, 0)

    def test_image_runs_each_build_and_is_added_once(self):
        MODULE.configure_fat_image(self.env, self.run_image)
        MODULE.configure_fat_image(self.env, self.run_image)
        self.assertEqual(len(self.calls), 4)
        self.assertEqual(self.calls[0][0], ["sdk-python", "-c", "import construct"])
        self.assertEqual(self.calls[1][0][-2:], ["--target", "fatfs_storage_bin"])
        self.assertTrue(self.calls[1][1]["check"])
        self.assertNotIn("IDF_TOOLS_PATH", self.calls[0][1]["env"])
        self.assertEqual(self.env["FLASH_EXTRA_IMAGES"], [("0x110000", str(self.build / "storage.bin"))])

    def test_no_content_and_clean_are_noops(self):
        self.env.clean = True
        MODULE.configure_fat_image(self.env, self.run_image)
        self.env.clean = False
        self.descriptor.unlink()
        MODULE.configure_fat_image(self.env, self.run_image)
        self.assertEqual(self.calls, [])

    def test_wrong_size_is_not_added_to_upload(self):
        def wrong_size(command, **kwargs):
            if "--build" in command:
                (self.build / "storage.bin").write_bytes(b"bad")
            return subprocess.CompletedProcess(command, 0)
        with self.assertRaisesRegex(RuntimeError, "partition size"):
            MODULE.configure_fat_image(self.env, wrong_size)
        self.assertEqual(self.env["FLASH_EXTRA_IMAGES"], [])

    def test_conflicting_upload_offset_is_rejected(self):
        self.env["FLASH_EXTRA_IMAGES"].append(("0x110000", "other.bin"))
        with self.assertRaisesRegex(RuntimeError, "Another upload image"):
            MODULE.configure_fat_image(self.env, self.run_image)

    def test_unaligned_manifest_is_rejected_before_build(self):
        self.manifest.write_text(json.dumps({"flash_files": {"0x110001": "storage.bin"}}), encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "aligned flash offset"):
            MODULE.configure_fat_image(self.env, self.run_image)
        self.assertEqual(self.calls, [])

    def test_image_build_failure_stops_upload(self):
        def failed(command, **kwargs):
            if "--build" in command:
                raise OSError("image build failed")
            return subprocess.CompletedProcess(command, 0)
        with self.assertRaisesRegex(OSError, "image build failed"):
            MODULE.configure_fat_image(self.env, failed)
        self.assertEqual(self.env["FLASH_EXTRA_IMAGES"], [])

    def test_missing_construct_is_installed_in_sdk_python(self):
        def missing(command, **kwargs):
            if command == ["sdk-python", "-c", "import construct"] and not self.calls:
                self.calls.append((command, kwargs))
                return subprocess.CompletedProcess(command, 1)
            return self.run_image(command, **kwargs)
        MODULE.configure_fat_image(self.env, missing)
        self.assertEqual(self.calls[1][0], ["sdk-python", "-m", "pip", "install", "--no-input",
                         "--disable-pip-version-check", "construct==2.10.70"])
        self.assertEqual(self.calls[2][0], ["sdk-python", "-c", "import construct"])
        self.assertEqual(self.calls[3][0][-2:], ["--target", "fatfs_storage_bin"])

    def test_dependency_install_failure_stops_image_and_upload(self):
        def failed(command, **kwargs):
            self.calls.append((command, kwargs))
            if "pip" in command:
                raise subprocess.CalledProcessError(1, command)
            return subprocess.CompletedProcess(command, 1)
        with self.assertRaises(subprocess.CalledProcessError):
            MODULE.configure_fat_image(self.env, failed)
        self.assertEqual(len(self.calls), 2)
        self.assertEqual(self.env["FLASH_EXTRA_IMAGES"], [])

    def test_missing_sdk_python_does_not_use_scons_python(self):
        (self.build / "CMakeCache.txt").write_text("", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "SDK Python interpreter"):
            MODULE.configure_fat_image(self.env, self.run_image)
        self.assertEqual(self.calls, [])


if __name__ == "__main__":
    unittest.main()

"""Offline runtime-packaging tests: synthetic binaries are never executed."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch


SPEC = importlib.util.spec_from_file_location("qemu_stage_runtime", Path(__file__).with_name("stage_runtime.py"))
STAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STAGE)


def pe(imports=(), machine=0x8664):
    data = bytearray(2048)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x80)
    data[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x84, machine, 1)
    struct.pack_into("<H", data, 0x94, 240)
    optional = 0x98
    struct.pack_into("<H", data, optional, 0x20B)
    struct.pack_into("<I", data, optional + 108, 16)
    size = (len(imports) + 1) * 20
    struct.pack_into("<II", data, optional + 120, 0x1000, size)
    struct.pack_into("<IIII", data, optional + 240 + 8, 1536, 0x1000, 1536, 512)
    cursor = 512 + size
    for index, name in enumerate(imports):
        encoded = name.encode("ascii") + b"\0"
        struct.pack_into("<IIIII", data, 512 + index * 20, 0, 0, 0, 0x1000 + cursor - 512, 0)
        data[cursor:cursor + len(encoded)] = encoded
        cursor += len(encoded)
    return bytes(data)


class StageRuntimeTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="espos-qemu-stage-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.source, self.package, self.runtime, self.build, self.crt = (
            self.root / name for name in ("source", "package", "runtime", "build", "crt"))
        self.write(self.source / "README.md", b"QEMU integration documentation\n")
        self.write(self.source / "COPYING", b"GPL fixture notice\n")
        self.write(self.source / "COPYING.LIB", b"LGPL fixture notice\n")
        self.write(self.source / "UPSTREAM.json", json.dumps({
            "version": "esp_develop_fixture", "source_url": "https://example.test/source.tar.gz",
            "repository": "https://example.test/qemu", "hosts": {"windows-x64": {
                "url": "https://example.test/archive.tar.xz", "sha256": "a" * 64, "size": 3000}}
        }).encode())
        self.write(self.package / STAGE.EXECUTABLE, pe(("KERNEL32.dll",)))
        self.write(self.package / "qemu/bin/qemu-system-xtensaw.exe", pe(("USER32.dll",)))
        self.write(self.package / "qemu/share/qemu/esp32s3_rev0_rom.bin", b"S3 ROM fixture")
        self.write(self.package / "qemu/share/qemu/esp32-v3-rom.bin", b"ESP32 ROM fixture")
        self.write(self.package / "qemu/lib/libfdt.a", b"complete package keeps library")
        self.write(self.package / "qemu/include/libfdt.h", b"complete package keeps header")
        self.repin()
        self.write(self.build / "bin/ESPOSProjectCreator.exe", pe(("MSVCP140.dll", "VCRUNTIME140_1.dll", "USER32.dll")))
        self.write(self.crt / "msvcp140.dll", pe(("VCRUNTIME140.dll", "api-ms-win-crt-runtime-l1-1-0.dll")))
        self.write(self.crt / "vcruntime140.dll", pe(("KERNEL32.dll",)))
        self.write(self.crt / "vcruntime140_1.dll", pe(("VCRUNTIME140.dll",)))
        self.write(self.crt / "unused.dll", pe())
        self.write(self.crt / "licenses/LVGL-LICENSE.txt", b"MIT LVGL fixture\n")
        self.write(self.crt / "licenses/MSVC-runtime-NOTICE.txt", b"Microsoft fixture notice\n")

    def write(self, file, data):
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)

    def repin(self):
        files = [{"path": file.relative_to(self.package).as_posix(), "size": file.stat().st_size,
                  "sha256": hashlib.sha256(file.read_bytes()).hexdigest()}
                 for file in sorted((self.package / "qemu").rglob("*")) if file.is_file()]
        self.write(self.package / "FILES.json", json.dumps({"source": "../UPSTREAM.json", "files": files}).encode())

    def stage(self, **kwargs):
        return STAGE.stage(self.package, self.runtime, source_root=self.source, **kwargs)

    def snapshot(self):
        return {file.relative_to(self.runtime).as_posix(): file.read_bytes()
                for file in self.runtime.rglob("*") if file.is_file()} if self.runtime.exists() else {}

    def test_complete_package_preserves_roms_headers_and_license_provenance(self):
        manifest = self.stage()
        self.assertEqual(manifest["format"], 1)
        self.assertEqual(manifest["target"], "win32-x64")
        self.assertEqual(manifest["executable"], STAGE.EXECUTABLE)
        names = {entry["path"] for entry in manifest["files"]}
        self.assertEqual(len(names), 12)
        self.assertIn("qemu/include/libfdt.h", names)
        self.assertIn("licenses/COPYING", names)
        self.assertIn("licenses/COPYING.LIB", names)
        self.assertIn("licenses/SOURCE.txt", names)
        self.assertIn(b"https://example.test/source.tar.gz", (self.runtime / "licenses/SOURCE.txt").read_bytes())
        self.assertEqual(json.loads((self.runtime / "FILES.json").read_text())["source"], "UPSTREAM.json")
        self.assertEqual(json.loads((self.runtime / "runtime-manifest.json").read_text()), manifest)
        for entry in manifest["files"]:
            data = (self.runtime / entry["path"]).read_bytes()
            self.assertEqual(entry["bytes"], len(data))
            self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())

    def test_modified_upstream_rejected_before_destination_changes(self):
        self.stage()
        before = self.snapshot()
        (self.package / "qemu/share/qemu/esp32s3_rev0_rom.bin").write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "checksum mismatch"):
            self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_unlisted_or_missing_upstream_files_are_rejected(self):
        for kind in ("extra", "missing"):
            with self.subTest(kind=kind):
                extra = self.package / "qemu/bin/unexpected.dll"
                if kind == "extra":
                    self.write(extra, b"unlisted input")
                else:
                    (self.package / "qemu/include/libfdt.h").unlink()
                with self.assertRaisesRegex(ValueError, "inventory|Missing"):
                    self.stage()
                self.assertFalse(self.runtime.exists())
                extra.unlink(missing_ok=True)

    def test_required_rom_and_windowed_binary_cannot_be_omitted_from_inventory(self):
        for name in ("qemu/share/qemu/esp32s3_rev0_rom.bin", "qemu/bin/qemu-system-xtensaw.exe"):
            original = (self.package / name).read_bytes()
            (self.package / name).unlink()
            self.repin()
            with self.assertRaisesRegex(ValueError, "Required upstream"):
                self.stage()
            self.write(self.package / name, original)
            self.repin()

    def test_malicious_and_case_duplicate_paths_are_rejected(self):
        original = (self.package / "FILES.json").read_bytes()
        for key in ("../escape", "/absolute", "C:/escape", "qemu/../escape", "qemu\\evil",
                    "qemu/CON.txt", "qemu/trailing.", "qemu/trailing ", "qemu/a:b", "qemu//file"):
            document = json.loads(original)
            document["files"][0]["path"] = key
            self.write(self.package / "FILES.json", json.dumps(document).encode())
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "Unsafe"):
                self.stage()
        document = json.loads(original)
        document["files"].append({**document["files"][0], "path": document["files"][0]["path"].upper().replace("QEMU/", "qemu/")})
        self.write(self.package / "FILES.json", json.dumps(document).encode())
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.stage()
        self.assertFalse(self.runtime.exists())

    def test_wrong_architecture_and_invalid_binary_are_rejected(self):
        for data in (b"not a PE", pe(machine=0x14C)):
            self.write(self.package / STAGE.EXECUTABLE, data)
            self.repin()
            with self.assertRaisesRegex(ValueError, "Windows x64 PE"):
                self.stage()
            self.assertFalse(self.runtime.exists())

    def test_missing_notice_does_not_damage_existing_runtime(self):
        self.stage()
        before = self.snapshot()
        (self.source / "COPYING.LIB").unlink()
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_repeat_keeps_timestamps_and_does_not_publish_user_state(self):
        self.stage()
        self.write(self.runtime / "user/private-state.json", b"retain local state")
        before = {file: file.stat().st_mtime_ns for file in self.runtime.rglob("*") if file.is_file()}
        manifest = self.stage()
        self.assertEqual(before, {file: file.stat().st_mtime_ns for file in before})
        self.assertNotIn("user/private-state.json", {entry["path"] for entry in manifest["files"]})

    def test_copy_failure_and_publish_failure_restore_previous_payload(self):
        self.stage()
        before = self.snapshot()
        self.write(self.source / "README.md", b"new documentation")
        with patch.object(STAGE.shutil, "copy2", side_effect=OSError("copy failed")):
            with self.assertRaisesRegex(OSError, "copy failed"):
                self.stage()
        self.assertEqual(self.snapshot(), before)
        self.write(self.source / "COPYING", b"new notice")
        install = STAGE._install
        calls = []

        def fail_second(prepared, target):
            calls.append(target)
            if len(calls) == 2:
                raise OSError("publish failed")
            return install(prepared, target)

        with patch.object(STAGE, "_install", side_effect=fail_second):
            with self.assertRaisesRegex(OSError, "publish failed"):
                self.stage()
        self.assertEqual(self.snapshot(), before)
        self.assertFalse(any(path.name.startswith(".qemu-") for path in self.runtime.rglob("*")))

    def test_runtime_cannot_overlap_input_package_or_build(self):
        for runtime in (self.package, self.package / "nested", self.root):
            with self.subTest(runtime=runtime), self.assertRaisesRegex(ValueError, "separate"):
                STAGE.stage(self.package, runtime, source_root=self.source)
        with self.assertRaisesRegex(ValueError, "separate"):
            STAGE.stage(self.package, self.build / "runtime", source_root=self.source,
                        viewer_build=self.build, crt_source=self.crt)

    def test_mapped_executable_can_be_retained_without_stopping_its_owner(self):
        target = self.root / "mapped.exe"
        prepared = self.root / "prepared"
        target.write_bytes(b"old mapped image")
        prepared.write_bytes(b"new image")
        replace = Path.replace

        def deny_replacing_mapped(path, destination):
            if path == prepared and Path(destination) == target and target.exists():
                raise PermissionError("image is mapped")
            return replace(path, destination)

        with patch.object(Path, "replace", deny_replacing_mapped):
            retained = STAGE._install(prepared, target)
        self.assertEqual(target.read_bytes(), b"new image")
        self.assertEqual(retained.read_bytes(), b"old mapped image")
        self.assertIn(".previous-", retained.name)

    def test_input_changed_during_copy_does_not_publish_partial_inventory(self):
        self.stage()
        before = self.snapshot()
        self.write(self.source / "README.md", b"planned documentation")
        copy = STAGE.shutil.copy2

        def change_during_copy(source, destination, *args, **kwargs):
            result = copy(source, destination, *args, **kwargs)
            if Path(source) == self.source / "README.md":
                Path(destination).write_bytes(b"unexpected concurrent input")
            return result

        with patch.object(STAGE.shutil, "copy2", side_effect=change_during_copy):
            with self.assertRaisesRegex(ValueError, "changed during staging"):
                self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_optional_viewer_import_closure_and_licenses_are_complete(self):
        manifest = self.stage(viewer_build=self.build, crt_source=self.crt)
        self.assertEqual(manifest["viewer"], "viewer/ESPOSProjectCreator.exe")
        names = {entry["path"] for entry in manifest["files"]}
        self.assertEqual({name for name in names if name.startswith("viewer/")}, {
            "viewer/ESPOSProjectCreator.exe", "viewer/msvcp140.dll", "viewer/vcruntime140.dll",
            "viewer/vcruntime140_1.dll", "viewer/licenses/LVGL-LICENSE.txt",
            "viewer/licenses/MSVC-runtime-NOTICE.txt"})
        self.assertNotIn("viewer/unused.dll", names)

    def test_missing_viewer_crt_or_license_rejects_before_mutation(self):
        self.stage()
        before = self.snapshot()
        with self.assertRaisesRegex(ValueError, "requires --crt-source"):
            self.stage(viewer_build=self.build)
        (self.crt / "vcruntime140.dll").unlink()
        with self.assertRaisesRegex(ValueError, "Missing framebuffer viewer DLL"):
            self.stage(viewer_build=self.build, crt_source=self.crt)
        self.write(self.crt / "vcruntime140.dll", pe())
        (self.crt / "licenses/LVGL-LICENSE.txt").unlink()
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.stage(viewer_build=self.build, crt_source=self.crt)
        self.assertEqual(self.snapshot(), before)

    def test_symlink_destination_rejected_without_writing_outside_runtime(self):
        outside = self.root / "outside"
        outside.mkdir()
        self.runtime.mkdir()
        try:
            (self.runtime / "licenses").symlink_to(outside, target_is_directory=True)
        except OSError as error:
            self.skipTest("Host does not permit symlinks: " + str(error))
        with self.assertRaisesRegex(ValueError, "Redirected"):
            self.stage()
        self.assertEqual(list(outside.iterdir()), [])


if __name__ == "__main__":
    unittest.main()

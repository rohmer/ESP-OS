"""Offline packaging tests; fake PE fixtures are parsed, never executed."""
import contextlib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch


SPEC = importlib.util.spec_from_file_location("trace_stage_runtime", Path(__file__).resolve().parents[1] / "scripts/stage_runtime.py")
STAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STAGE)


def pe(imports=(), machine=0x8664):
    """A bounded PE32+ import table sufficient for the staging parser."""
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
        temporary = tempfile.TemporaryDirectory(prefix="espos-trace-stage-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.build, self.source, self.crt, self.runtime = (self.root / name for name in ("build", "source", "crt", "runtime"))
        self.write(self.build / "bin/ESPOSTrace.exe", pe(("KERNEL32.dll", "MSVCP140.dll", "VCRUNTIME140_1.dll")))
        self.write(self.crt / "msvcp140.dll", pe(("VCRUNTIME140.dll", "api-ms-win-crt-runtime-l1-1-0.dll")))
        self.write(self.crt / "vcruntime140.dll", pe(("KERNEL32.dll",)))
        self.write(self.crt / "vcruntime140_1.dll", pe(("VCRUNTIME140.dll",)))
        self.write(self.crt / "concrt140.dll", pe())
        self.write(self.build / "bin/TraceModelTests.exe", b"never ship tests")
        self.write(self.source / "README.md", b"# ESP-OS Trace\n")
        self.write(self.source / "data/demo.etrace", b"@ETR,1,H,7,1000000,1,128\n")
        self.write(self.build / "_deps/lvgl-src/LICENCE.txt", b"MIT LVGL fixture notice\n")

    def write(self, path, contents):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(contents)

    def stage(self, **options):
        return STAGE.stage(self.build, self.runtime, crt_dir=self.crt, source_root=self.source, **options)

    def snapshot(self):
        return {file.relative_to(self.runtime).as_posix(): file.read_bytes()
                for file in self.runtime.rglob("*") if file.is_file()} if self.runtime.exists() else {}

    def test_parser_reads_imports_without_executing_images(self):
        self.assertEqual(STAGE.pe_imports(self.build / "bin/ESPOSTrace.exe"),
                         ["KERNEL32.dll", "MSVCP140.dll", "VCRUNTIME140_1.dll"])

    def test_manifest_has_complete_required_dependencies_not_tests_or_unused_crt(self):
        manifest = self.stage()
        self.assertEqual(manifest["format"], 1)
        self.assertEqual(manifest["target"], "win32-x64")
        paths = {entry["path"] for entry in manifest["files"]}
        self.assertEqual(paths, {"ESPOSTrace.exe", "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll",
                                "README.md", "licenses/LVGL-LICENSE.txt", "licenses/MSVC-runtime-NOTICE.txt", "data/demo.etrace"})
        self.assertNotIn("TraceModelTests.exe", paths)
        self.assertNotIn("concrt140.dll", paths)
        self.assertEqual(json.loads((self.runtime / "runtime-manifest.json").read_text()), manifest)
        for entry in manifest["files"]:
            data = (self.runtime / entry["path"]).read_bytes()
            self.assertEqual(entry["bytes"], len(data))
            self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())

    def test_missing_required_dll_rejects_before_touching_previous_runtime(self):
        self.stage()
        before = self.snapshot()
        (self.crt / "vcruntime140.dll").unlink()
        with self.assertRaisesRegex(ValueError, "Required viewer DLL is missing"):
            self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_binary_or_dependency_wrong_architecture_is_rejected(self):
        for target in (self.build / "bin/ESPOSTrace.exe", self.crt / "msvcp140.dll"):
            original = target.read_bytes()
            target.write_bytes(pe(machine=0x14C))
            with self.assertRaisesRegex(ValueError, "Windows x64"):
                self.stage()
            self.assertFalse(self.runtime.exists())
            target.write_bytes(original)

    def test_malformed_pe_is_rejected_before_staging(self):
        for data in (b"not a PE", b"MZ", b"MZ" + b"\xff" * 200):
            (self.build / "bin/ESPOSTrace.exe").write_bytes(data)
            with self.assertRaisesRegex(ValueError, "PE image"):
                self.stage()
            self.assertFalse(self.runtime.exists())

    def test_missing_license_preserves_existing_runtime(self):
        self.stage()
        before = self.snapshot()
        (self.build / "_deps/lvgl-src/LICENCE.txt").unlink()
        with self.assertRaisesRegex(ValueError, "LVGL license"):
            self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_matching_configured_lvgl_source_license_is_used(self):
        (self.build / "_deps/lvgl-src/LICENCE.txt").unlink()
        lvgl = self.root / "LVGL source with spaces"
        self.write(lvgl / "LICENCE.txt", b"configured LVGL MIT notice\n")
        self.write(self.build / "CMakeCache.txt", ("ESPOS_TRACE_LVGL_DIR:PATH=" + str(lvgl) + "\n").encode())
        self.stage()
        self.assertEqual((self.runtime / "licenses/LVGL-LICENSE.txt").read_bytes(), b"configured LVGL MIT notice\n")

    def test_repeated_identical_stage_keeps_timestamps_and_user_state(self):
        self.stage()
        self.write(self.runtime / "user-state/private.capture", b"keep local data")
        before = {file: file.stat().st_mtime_ns for file in self.runtime.rglob("*") if file.is_file()}
        manifest = self.stage()
        self.assertEqual(before, {file: file.stat().st_mtime_ns for file in before})
        self.assertEqual((self.runtime / "user-state/private.capture").read_bytes(), b"keep local data")
        self.assertNotIn("user-state/private.capture", {entry["path"] for entry in manifest["files"]})

    def test_failed_publication_rolls_back_files_and_manifest(self):
        self.stage()
        before = self.snapshot()
        self.write(self.source / "README.md", b"changed readme")
        self.write(self.build / "bin/ESPOSTrace.exe", pe(("MSVCP140.dll",)))
        install = STAGE._install

        def fail_readme(prepared, destination):
            if destination.name == "README.md":
                raise OSError("injected publication failure")
            return install(prepared, destination)

        with patch.object(STAGE, "_install", side_effect=fail_readme), self.assertRaisesRegex(OSError, "injected"):
            self.stage()
        self.assertEqual(self.snapshot(), before)

    def test_input_changed_while_copying_cannot_publish_bad_hashes(self):
        copy = STAGE.shutil.copy2

        def changed(origin, destination):
            result = copy(origin, destination)
            if Path(origin).name == "ESPOSTrace.exe":
                Path(destination).write_bytes(b"changed input")
            return result

        with patch.object(STAGE.shutil, "copy2", side_effect=changed), self.assertRaisesRegex(ValueError, "changed during staging"):
            self.stage()
        self.assertFalse((self.runtime / "runtime-manifest.json").exists())
        self.assertEqual(self.snapshot(), {})

    def test_documentation_and_provided_vendor_notice_are_preserved(self):
        notice, protocol = self.root / "vendor-notice.txt", self.root / "tracing.md"
        self.write(notice, b"unchanged supplied vendor notice\n")
        self.write(protocol, b"# ESP-OS trace protocol\n")
        self.stage(crt_notice=notice, protocol=protocol)
        self.assertEqual((self.runtime / "licenses/MSVC-runtime-NOTICE.txt").read_bytes(), notice.read_bytes())
        self.assertEqual((self.runtime / "docs/tracing.md").read_bytes(), protocol.read_bytes())

    def test_runtime_must_not_overlap_build_or_crt_source(self):
        for destination in (self.build, self.build / "runtime", self.root, self.crt):
            with self.assertRaisesRegex(ValueError, "separate"):
                STAGE.stage(self.build, destination, crt_dir=self.crt, source_root=self.source)

    def test_redirected_resource_directory_is_rejected_before_publication(self):
        outside = self.root / "outside"
        outside.mkdir()
        self.runtime.mkdir()
        try:
            (self.runtime / "licenses").symlink_to(outside, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("Directory symlinks are unavailable")
        with self.assertRaisesRegex(ValueError, "redirect outside"):
            self.stage()
        self.assertEqual(list(outside.iterdir()), [])
        self.assertFalse((self.runtime / "ESPOSTrace.exe").exists())

    def test_crt_source_cli_alias_selects_the_existing_runtime(self):
        with patch.object(STAGE, "stage", return_value={"files": []}) as function, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(STAGE.main(["--build", str(self.build), "--runtime", str(self.runtime), "--crt-source", str(self.crt)]), 0)
        self.assertEqual(function.call_args.kwargs["crt_dir"], self.crt)


if __name__ == "__main__":
    unittest.main()

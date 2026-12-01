"""Artifact inspection stays read-only and cannot fall back to serial flash reads."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "resources"))
import espos_inspect as inspection


class InspectionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="espos-inspect-")
        self.root = Path(self.temp.name).resolve()
        self.build = self.root / "build with spaces"
        self.build.mkdir()
        self.plan = types.SimpleNamespace(project=self.root, python=sys.executable,
            environment=dict(os.environ), target="esp32s3", sdk=self.root / "sdk", export_command=None)

    def tearDown(self):
        self.temp.cleanup()

    def test_build_description_selects_exact_artifacts_and_rejects_escape(self):
        (self.build / "chosen.elf").write_bytes(b"ELF")
        (self.build / "chosen.map").write_text("map")
        description = self.build / "project_description.json"
        description.write_text(json.dumps({"app_elf": "chosen.elf"}))
        self.assertEqual(inspection.artifact(self.build, None, ".map", "app_map"), self.build / "chosen.map")
        (self.root / "outside.elf").write_bytes(b"outside")
        description.write_text(json.dumps({"app_elf": "../outside.elf"}))
        with self.assertRaisesRegex(ValueError, "outside"):
            inspection.artifact(self.build, None, ".elf", "app_elf")

    def test_ambiguous_map_requires_explicit_choice(self):
        for name in ("first.map", "second.map"):
            (self.build / name).write_text("map")
        with self.assertRaisesRegex(ValueError, "Select an existing"):
            inspection.artifact(self.build, None, ".map", "app_map")
        self.assertEqual(inspection.artifact(self.build, self.build / "second.map", ".map", "app_map"), self.build / "second.map")

    def test_size_uses_existing_map_and_never_executes_a_build_or_idf_py(self):
        filename = self.build / "app.map"
        filename.write_text("existing map")
        args = types.SimpleNamespace(map_file=str(filename))
        with patch.object(inspection, "invoke", return_value="{}") as invoke:
            result = inspection.size_report(self.plan, self.build, args)
        self.assertEqual(result["mapFile"], str(filename))
        self.assertEqual(invoke.call_count, 3)
        for call in invoke.call_args_list:
            command = list(map(str, call.args[1]))
            self.assertIn("esp_idf_size", command)
            self.assertNotIn("idf.py", " ".join(command))
            self.assertNotIn("build", command)
            self.assertEqual(command[-1], str(filename))
        self.assertEqual(filename.read_text(), "existing map")

    def test_crash_requires_local_file_and_passes_matching_elf_to_sdk_decoder(self):
        args = types.SimpleNamespace(core_file=None, elf_file=None, core_format="auto")
        with self.assertRaisesRegex(ValueError, "local crash"):
            inspection.crash_report(self.plan, self.build, args)
        core, elf, gdb = self.root / "saved crash.bin", self.build / "app.elf", self.root / "gdb.exe"
        core.write_bytes(b"CORE"); elf.write_bytes(b"ELF"); gdb.write_bytes(b"tool")
        args.core_file = str(core); args.elf_file = str(elf)
        with patch.object(inspection, "gdb_executable", return_value=gdb), patch.object(inspection, "invoke", return_value="stack frames") as invoke:
            result = inspection.crash_report(self.plan, self.build, args)
        command = list(map(str, invoke.call_args.args[1]))
        self.assertEqual(command[command.index("--core") + 1], str(core))
        self.assertEqual(command[command.index("--gdb") + 1], str(gdb))
        self.assertNotIn("--port", command)
        self.assertEqual(command[-1], str(elf))
        self.assertEqual(result["text"], "stack frames")

    def test_sdk_export_failure_is_redacted(self):
        core, elf = self.root / "dump.bin", self.build / "app.elf"
        core.write_bytes(b"CORE"); elf.write_bytes(b"ELF")
        self.plan.export_command = ["sdk-export"]
        args = types.SimpleNamespace(core_file=str(core), elf_file=str(elf), core_format="auto")
        with patch.object(inspection, "gdb_executable", return_value=self.root / "gdb"), patch.object(inspection, "invoke", side_effect=ValueError("https://user:password@example.invalid")):
            with self.assertRaisesRegex(ValueError, "could not be exported") as result:
                inspection.crash_report(self.plan, self.build, args)
        self.assertNotIn("password", str(result.exception))

    def test_owned_inspection_timeout_stops_its_child(self):
        with self.assertRaises(subprocess.TimeoutExpired):
            inspection.invoke(self.plan, [sys.executable, "-c", "import time; time.sleep(10)"], timeout=0.15)


if __name__ == "__main__":
    unittest.main()

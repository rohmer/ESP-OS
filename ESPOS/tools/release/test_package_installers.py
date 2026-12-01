from pathlib import Path
import hashlib
import json
import tempfile
import unittest
import zipfile

from package_installers import collect


class InstallerPackageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.setup = self.root / "LVGL-UI-Creator-0.9.6.2-windows-x64-setup.exe"
        self.setup.write_bytes(b"MZ" + bytes(128) + b"\xef\xbe\xad\xdeNullsoftInst" + bytes(256))
        self.workbench = self.root / "CorpusWorkbench-0.9.6.2-windows-x64-setup.exe"
        self.workbench.write_bytes(self.setup.read_bytes())
        self.extension = self.root / "ESP-OS-0.9.6.2-windows-x64-setup.exe"
        self.extension.write_bytes(self.setup.read_bytes() + b"ESP-OS")
        self.raw_vsix = self.root / "esp-os-tools-0.9.6.2-win32-x64.vsix"
        with zipfile.ZipFile(self.raw_vsix, "w") as archive:
            archive.writestr("[Content_Types].xml", "<Types/>")
            archive.writestr("extension.vsixmanifest", "<PackageManifest/>")
            archive.writestr("extension/package.json", json.dumps({"version": "0.9.6+2", "esposRelease": "0.9.6.2"}))
        def record(path):
            return {"file": path.name, "bytes": path.stat().st_size, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
        self.child = {**record(self.workbench), "version": "0.9.6.2", "automaticInstall": True}
        for parent in [self.setup, self.extension]:
            Path(str(parent) + ".manifest.json").write_text(json.dumps({"installer": record(parent), "corpusWorkbench": self.child}))

    def test_only_installers_enter_directory_and_zip(self):
        result = collect("0.9.6.2", [self.setup, self.extension, self.workbench], self.root / "installers", self.root / "evidence", self.root / "release.zip")
        expected = {self.setup.name, self.extension.name, self.workbench.name}
        self.assertEqual({item.name for item in (self.root / "installers").iterdir()}, expected)
        with zipfile.ZipFile(self.root / "release.zip") as archive:
            self.assertEqual(set(archive.namelist()), expected)
        self.assertEqual(len(result["packages"]), 3)
        self.assertTrue((self.root / "evidence/release.json").is_file())
        collect("0.9.6.2", [self.setup, self.extension, self.workbench], self.root / "installers", self.root / "evidence")

    def test_archives_and_application_executables_are_rejected(self):
        for name, data in [("source-0.9.6.2.zip", b"source"), ("logs-0.9.6.2.txt", b"log"),
                           ("app-0.9.6.2-setup.exe", b"MZ" + bytes(256))]:
            candidate = self.root / name
            candidate.write_bytes(data)
            with self.subTest(file=name), self.assertRaises(ValueError):
                collect("0.9.6.2", [candidate, self.workbench], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())

    def test_stale_outputs_and_inside_evidence_are_preserved(self):
        output = self.root / "installers"
        output.mkdir()
        stale = output / "old-build.log"
        stale.write_bytes(b"keep")
        with self.assertRaises(ValueError):
            collect("0.9.6.2", [self.setup, self.workbench], output, self.root / "evidence")
        self.assertEqual(stale.read_bytes(), b"keep")
        with self.assertRaises(ValueError):
            collect("0.9.6.2", [self.setup, self.workbench], self.root / "new", self.root / "new/evidence")

    def test_installer_version_mismatch_is_rejected_before_writes(self):
        with self.assertRaises(ValueError):
            collect("0.9.6.3", [self.extension, self.workbench], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())

    def test_releases_cannot_omit_corpus_workbench(self):
        with self.assertRaisesRegex(ValueError, "Corpus Workbench installer"):
            collect("0.9.6.2", [self.setup, self.extension], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())

    def test_primary_setups_require_automatic_matching_workbench(self):
        producer = Path(str(self.setup) + ".manifest.json")
        original = json.loads(producer.read_text())
        for change in [{"automaticInstall": False}, {"sha256": "0" * 64}, {"version": "0.9.6.1"}]:
            changed = {**original, "corpusWorkbench": {**self.child, **change}}
            producer.write_text(json.dumps(changed))
            with self.subTest(change=change), self.assertRaises(ValueError):
                collect("0.9.6.2", [self.setup, self.workbench], self.root / "installers", self.root / "evidence")
            self.assertFalse((self.root / "installers").exists())
        producer.unlink()
        with self.assertRaisesRegex(ValueError, "producer manifest"):
            collect("0.9.6.2", [self.setup, self.workbench], self.root / "installers", self.root / "evidence")

    def test_development_parent_artifacts_are_rejected(self):
        producer = Path(str(self.extension) + ".manifest.json")
        original = json.loads(producer.read_text())
        for field in ["developmentFixture", "sourceDirty"]:
            producer.write_text(json.dumps({**original, field: True}))
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "Development"):
                collect("0.9.6.2", [self.extension, self.workbench], self.root / "installers", self.root / "evidence")
            self.assertFalse((self.root / "installers").exists())

    def test_parent_mutation_and_raw_vsix_are_rejected(self):
        self.setup.write_bytes(self.setup.read_bytes() + b"changed")
        with self.assertRaisesRegex(ValueError, "Parent installer bytes"):
            collect("0.9.6.2", [self.setup, self.workbench], self.root / "installers", self.root / "evidence")
        with self.assertRaisesRegex(ValueError, "ESP-OS setup"):
            collect("0.9.6.2", [self.raw_vsix, self.workbench], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())


if __name__ == "__main__":
    unittest.main()

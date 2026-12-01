from pathlib import Path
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
        self.setup = self.root / "LVGL-UI-Creator-0.9.6.1-windows-x64-setup.exe"
        self.setup.write_bytes(b"MZ" + bytes(128) + b"\xef\xbe\xad\xdeNullsoftInst" + bytes(256))
        self.workbench = self.root / "CorpusWorkbench-0.9.6.1-windows-x64-setup.exe"
        self.workbench.write_bytes(self.setup.read_bytes())
        self.extension = self.root / "esp-os-tools-0.9.6.1-win32-x64.vsix"
        with zipfile.ZipFile(self.extension, "w") as archive:
            archive.writestr("[Content_Types].xml", "<Types/>")
            archive.writestr("extension.vsixmanifest", "<PackageManifest/>")
            archive.writestr("extension/package.json", json.dumps({"version": "0.9.6+1", "esposRelease": "0.9.6.1"}))

    def test_only_installers_enter_directory_and_zip(self):
        result = collect("0.9.6.1", [self.setup, self.extension, self.workbench], self.root / "installers", self.root / "evidence", self.root / "release.zip")
        expected = {self.setup.name, self.extension.name, self.workbench.name}
        self.assertEqual({item.name for item in (self.root / "installers").iterdir()}, expected)
        with zipfile.ZipFile(self.root / "release.zip") as archive:
            self.assertEqual(set(archive.namelist()), expected)
        self.assertEqual(len(result["packages"]), 3)
        self.assertTrue((self.root / "evidence/release.json").is_file())
        collect("0.9.6.1", [self.setup, self.extension, self.workbench], self.root / "installers", self.root / "evidence")

    def test_archives_and_application_executables_are_rejected(self):
        for name, data in [("source-0.9.6.1.zip", b"source"), ("logs-0.9.6.1.txt", b"log"),
                           ("app-0.9.6.1-setup.exe", b"MZ" + bytes(256))]:
            candidate = self.root / name
            candidate.write_bytes(data)
            with self.subTest(file=name), self.assertRaises(ValueError):
                collect("0.9.6.1", [candidate, self.workbench], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())

    def test_stale_outputs_and_inside_evidence_are_preserved(self):
        output = self.root / "installers"
        output.mkdir()
        stale = output / "old-build.log"
        stale.write_bytes(b"keep")
        with self.assertRaises(ValueError):
            collect("0.9.6.1", [self.setup, self.workbench], output, self.root / "evidence")
        self.assertEqual(stale.read_bytes(), b"keep")
        with self.assertRaises(ValueError):
            collect("0.9.6.1", [self.setup, self.workbench], self.root / "new", self.root / "new/evidence")

    def test_installer_version_mismatch_is_rejected_before_writes(self):
        with self.assertRaises(ValueError):
            collect("0.9.6.2", [self.extension], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())

    def test_releases_cannot_omit_corpus_workbench(self):
        with self.assertRaisesRegex(ValueError, "Corpus Workbench installer"):
            collect("0.9.6.1", [self.setup, self.extension], self.root / "installers", self.root / "evidence")
        self.assertFalse((self.root / "installers").exists())


if __name__ == "__main__":
    unittest.main()

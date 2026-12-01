"""Portable release-input and installer inventory contract tests."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
import zipfile

import build_installer as packaging


class PackagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.addCleanup(self.temporary.cleanup)

    def vsix(self, *, version="0.9.6.2", release="0.9.6.2", architecture="win32-x64"):
        path = self.root / f"esp-os-tools-{version}-win32-x64.vsix"
        semver = ".".join(version.split(".")[:3]) + "+" + version.split(".")[3]
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("extension/package.json", json.dumps(dict(name="esp-os-tools", publisher="rohmer", esposRelease=release, version=semver)))
            archive.writestr("extension.vsixmanifest", f'<PackageManifest><Metadata><Identity Id="esp-os-tools" Publisher="rohmer" Version="{semver}" TargetPlatform="{architecture}"/></Metadata></PackageManifest>')
            archive.writestr("extension/out/extension.js", "// contract fixture")
            archive.writestr("[Content_Types].xml", "<Types/>")
        return path

    def child(self):
        path = self.root / "CorpusWorkbench-0.9.6.2-windows-x64-setup.exe"
        # Only a format-validation fixture; no fixture is executed or released.
        path.write_bytes(b"MZ" + b"\0" * 512 + b"\xef\xbe\xad\xdeNullsoftInst")
        value = packaging.digest(path)
        Path(str(path) + ".sha256").write_text(value + "  " + path.name, encoding="ascii")
        Path(str(path) + ".manifest.json").write_text(json.dumps(dict(file=path.name, version="0.9.6.2", bytes=path.stat().st_size, sha256=value)), encoding="utf-8")
        return path

    def test_matching_vsix_identity(self):
        result = packaging.validate_vsix(self.vsix(), "0.9.6.2")
        self.assertEqual(result["version"], "0.9.6.2")
        self.assertEqual(len(result["sha256"]), 64)

    def test_wrong_vsix_release_or_architecture(self):
        for properties in ({"release": "0.9.6.1"}, {"architecture": "linux-x64"}):
            with self.subTest(properties=properties), self.assertRaises(ValueError):
                packaging.validate_vsix(self.vsix(**properties), "0.9.6.2")

    def test_missing_vsix_runtime_is_rejected(self):
        path = self.vsix()
        with zipfile.ZipFile(path, "w") as archive: archive.writestr("extension/package.json", "{}")
        with self.assertRaises(ValueError): packaging.validate_vsix(path, "0.9.6.2")

    def test_child_metadata_has_mandatory_automatic_install(self):
        result = packaging.validate_workbench(self.child(), "0.9.6.2")
        self.assertIs(result["automaticInstall"], True)

    def test_checksum_manifest_and_filename_are_all_checked(self):
        path = self.child()
        Path(str(path) + ".sha256").write_text("0" * 64, encoding="ascii")
        with self.assertRaises(ValueError): packaging.validate_workbench(path, "0.9.6.2")
        path = self.child()
        data = json.loads(Path(str(path) + ".manifest.json").read_text())
        data["version"] = "0.9.6.1"
        Path(str(path) + ".manifest.json").write_text(json.dumps(data))
        with self.assertRaises(ValueError): packaging.validate_workbench(path, "0.9.6.2")
        with self.assertRaises(ValueError): packaging.validate_workbench(path, "0.9.6.1")

    def test_non_nsis_executable_is_rejected(self):
        path = self.child(); path.write_bytes(b"MZ" + b"x" * 1024)
        with self.assertRaises(ValueError): packaging.validate_workbench(path, "0.9.6.2")

    def test_version_resource_bounds(self):
        self.assertEqual(packaging.version_number("0.9.6.2"), "0.9.6.2")
        for invalid in ("0.9.6", "0.9.6.65536", "0.9.6.2+bad", "-1.9.6.2"):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError): packaging.version_number(invalid)

    def test_exact_owned_file_uninstall_and_literal_dollar(self):
        target = self.root / "Files.nsh"
        packaging.write_macros(self.root, [{"path": "packages/safe$file.vsix"}, {"path": "README.txt"}], target)
        script = target.read_text(encoding="utf-8")
        self.assertIn('File "/oname=safe$$file.vsix"', script)
        self.assertIn('Delete "$INSTDIR\\packages\\safe$$file.vsix"', script)
        self.assertIn('RMDir "$INSTDIR\\packages"', script)
        self.assertNotIn("/r", script.lower())
        self.assertNotIn("components", script)

    def test_payload_traversal_and_control_characters_rejected(self):
        for name in ("../outside", "/root", "c:/drive", "a\\b", "a/../b", "a/./b", "a*file"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                packaging.write_macros(self.root, [{"path": name}], self.root / "Files.nsh")
        with self.assertRaises(ValueError): packaging.nsi_quote("bad\npath")

    def test_runtime_has_no_optional_child_or_automatic_editor_restart(self):
        source = (packaging.HERE / "Installer.nsi").read_text(encoding="utf-8")
        self.assertNotIn("Section /o", source)
        self.assertNotIn("--reload", source)
        self.assertNotIn("taskkill", source.lower())
        self.assertIn('StrCmp $0 "0" 0 workbench_failed', source)
        self.assertIn('StrCmp $0 "0" 0 code_failed', source)
        self.assertIn('StrCmp $2 "${RELEASE_VERSION}" 0 workbench_failed', source)


if __name__ == "__main__": unittest.main()

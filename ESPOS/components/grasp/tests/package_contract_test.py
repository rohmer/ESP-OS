"""Offline package identity, licensing and public-name checks."""
import hashlib
import json
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]


class PackageContract(unittest.TestCase):
    def test_upstream_and_license_are_preserved(self):
        provenance = json.loads((ROOT / "UPSTREAM.json").read_text(encoding="utf-8"))
        self.assertEqual(provenance["name"], "grasp")
        self.assertEqual(provenance["based_on"]["repository"], "https://github.com/ZekStack/strata")
        self.assertEqual(provenance["based_on"]["revision"], "c42e5b11a5e71ca3c1c15b129744a330aeaaedf1")
        license_bytes = (ROOT / "LICENSE.md").read_bytes()
        self.assertEqual(hashlib.sha256(license_bytes).hexdigest(), provenance["license_sha256"])
        self.assertIn(b"Copyright (c) 2026 ZekStack", license_bytes)
        self.assertIn(b"MIT License", license_bytes)
        self.assertTrue(provenance["upstream_files"])
        for entry in provenance["upstream_files"]:
            self.assertRegex(entry["sha256"], r"^[0-9a-f]{64}$")
            self.assertNotIn("..", Path(entry["path"]).parts)

    def test_public_code_uses_grasp_name(self):
        for directory in ("include", "src"):
            for path in (ROOT / directory).rglob("*"):
                if path.is_file():
                    with self.subTest(path=path.relative_to(ROOT)):
                        self.assertIsNone(re.search(r"\b(?:Strata|STRATA|strata)\b",
                                                    path.read_text(encoding="utf-8")))
        self.assertTrue((ROOT / "include/Grasp.h").is_file())
        self.assertTrue((ROOT / "include/grasp/grasp.h").is_file())

    def test_json_dependency_and_optional_adapter(self):
        provenance = json.loads((ROOT / "NLOHMANN_UPSTREAM.json").read_text(encoding="utf-8"))
        self.assertEqual(provenance["name"], "nlohmann/json")
        self.assertEqual(provenance["version"], "3.12.0")
        for kind in ("header", "license"):
            path = ROOT / provenance[kind + "_path"]
            self.assertTrue(path.is_file())
            self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), provenance[kind + "_sha256"])
        self.assertTrue((ROOT / "include/grasp/json/Json.h").is_file())
        self.assertFalse((ROOT / "include/grasp/arduinojson/Allocator.h").exists())
        self.assertNotIn("#include <grasp/json/Json.h>", (ROOT / "include/Grasp.h").read_text())
        for directory in ("include", "src"):
            for path in (ROOT / directory).rglob("*"):
                if path.is_file():
                    self.assertNotIn("#include <ArduinoJson.h>", path.read_text(encoding="utf-8"))

    def test_documentation_local_links_resolve(self):
        for path in (ROOT / "README.md", ROOT.parents[1] / "docs/memory-management.md",
                     ROOT.parents[1] / "examples/grasp/README.md"):
            for target in re.findall(r"\]\(([^)]+)\)", path.read_text(encoding="utf-8")):
                if "://" in target or target.startswith("#"):
                    continue
                with self.subTest(document=path, link=target):
                    self.assertTrue((path.parent / target.split("#", 1)[0]).exists())


if __name__ == "__main__":
    unittest.main()

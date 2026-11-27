"""Offline provenance, licensing, public naming and documentation integrity."""
import hashlib
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PackageContract(unittest.TestCase):
    def test_license_and_upstream_pin(self):
        provenance = json.loads((ROOT / "UPSTREAM.json").read_text(encoding="utf-8"))
        self.assertEqual(provenance["name"], "Aspect")
        self.assertEqual(provenance["based_on"]["repository"], "https://github.com/ZekStack/phase")
        self.assertEqual(provenance["based_on"]["revision"], "d6530d6038daad6ed7590382ae68fa7f75ae330b")
        license_bytes = (ROOT / "LICENSE.md").read_bytes()
        self.assertEqual(hashlib.sha256(license_bytes).hexdigest(), provenance["license_sha256"])
        self.assertIn(b"Copyright (c) 2026 zekageri", license_bytes)
        for entry in provenance["upstream_files"]:
            self.assertRegex(entry["sha256"], r"^[a-f0-9]{64}$")
            self.assertNotIn("..", Path(entry["path"]).parts)

    def test_production_naming(self):
        for directory in ("src", "include"):
            for path in (ROOT / directory).rglob("*"):
                if path.is_file():
                    text = path.read_text(encoding="utf-8")
                    with self.subTest(path=path):
                        self.assertIsNone(re.search(r"\b(?:Phase|PHASE|phase|Strata|STRATA|strata)\b", text))
        self.assertTrue((ROOT / "include/Aspect.h").is_file())
        self.assertTrue((ROOT / "include/aspect/Aspect.h").is_file())

    def test_documentation_links(self):
        documents = [ROOT / "README.md"] + list((ROOT / "docs").glob("*.md"))
        for document in documents:
            for target in re.findall(r"\]\(([^)]+)\)", document.read_text(encoding="utf-8")):
                if "://" in target or target.startswith("#"):
                    continue
                with self.subTest(document=document, target=target):
                    self.assertTrue((document.parent / target.split("#", 1)[0]).exists())


if __name__ == "__main__":
    unittest.main()

"""Validate JSON long-press data and its immutable native representation."""

import importlib.util
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
LAYOUTS = ROOT / "Keyboard" / "AdvancedKeyboard" / "layout"
SPEC = importlib.util.spec_from_file_location("keyboard_layout_generator", LAYOUTS / "generate_layout.py")
GENERATOR = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(GENERATOR)


def profile(variants=None, action=None):
    key = {"id": "a", "label": "A", "action": action or {"type": "insert", "text": "A"}}
    if variants is not None:
        key["variants"] = variants
    return {"version": 1, "id": "test-keyboard", "width": 1, "initialLayout": "letters",
            "layouts": {"letters": {"rows": [{"keys": [key]}]}}}


class KeyboardVariantTests(unittest.TestCase):
    def test_legacy_and_explicit_empty_lists_have_no_variant_table(self):
        legacy = GENERATOR.generate(profile())
        self.assertEqual(legacy, GENERATOR.generate(profile([])))
        self.assertIn(b"nullptr, 0}", legacy)
        self.assertNotIn(b"_variants[]", legacy)

    def test_unicode_and_combining_sequences_are_utf8_literals(self):
        data = GENERATOR.generate(profile(["\u00c0", "\u0390", "\u0915\u093c", "\U0001f642"]))
        self.assertIn(b'"\\303\\200"', data)
        self.assertIn(b'"\\340\\244\\225\\340\\244\\274"', data)
        self.assertIn(b"_variants, 4}", data)
        data.decode("ascii")

    def test_bad_lists_are_rejected(self):
        for variants in ("\u00c0", {}, 2, [None], [3], [""], ["\u00c0", "\u00c0"]):
            with self.subTest(variants=variants), self.assertRaises(ValueError):
                GENERATOR.generate(profile(variants))

    def test_explicit_null_list_is_rejected(self):
        value = profile()
        value["layouts"]["letters"]["rows"][0]["keys"][0]["variants"] = None
        with self.assertRaises(ValueError):
            GENERATOR.generate(value)

    def test_controls_surrogates_and_line_separators_are_rejected(self):
        for text in ("\0", "a\n", "\t", "\x7f", "\x85", "\u2028", "\u2029", "\ud800", "\udfff"):
            with self.subTest(text=ascii(text)), self.assertRaises(ValueError):
                GENERATOR.generate(profile([text]))

    def test_system_keys_cannot_have_variants_even_if_list_is_empty(self):
        for kind in ("shift", "shift_lock", "backspace", "enter", "switch_layout"):
            action = {"type": kind}
            if kind == "switch_layout":
                action["layout"] = "letters"
            for choices in ([], ["A"]):
                with self.subTest(kind=kind, choices=choices), self.assertRaises(ValueError):
                    GENERATOR.generate(profile(choices, action))

    def test_all_profiles_compile_and_have_curated_variants(self):
        for directory in (ROOT / "Keyboards", LAYOUTS):
            for path in directory.glob("*.json"):
                if path.name == "keyboard.schema.json":
                    continue
                with self.subTest(path=path):
                    definition = json.loads(path.read_text(encoding="utf-8"))
                    GENERATOR.generate(definition)
                    keys = [key for layout in definition["layouts"].values()
                            for row in layout["rows"] for key in row["keys"]]
                    self.assertTrue(any(key.get("variants") for key in keys))
                    for key in keys:
                        if key["action"] == {"type": "insert", "text": "A"}:
                            self.assertEqual(key["variants"][:6], list("\u00c0\u00c1\u00c2\u00c3\u00c4\u00c5"))

    def test_checked_in_headers_match_definitions(self):
        for path in LAYOUTS.glob("*.json"):
            if path.name == "keyboard.schema.json":
                continue
            with self.subTest(path=path):
                symbol = path.stem.replace("-", "_").lower()
                definition = json.loads(path.read_text(encoding="utf-8"))
                expected = GENERATOR.generate(definition).replace(b"en_us_qwerty", symbol.encode("ascii"))
                self.assertEqual((LAYOUTS.parent / (symbol + ".generated.h")).read_bytes(), expected)

    def test_schemas_match(self):
        self.assertEqual(json.loads((ROOT / "Keyboards" / "keyboard.schema.json").read_text()),
                         json.loads((LAYOUTS / "keyboard.schema.json").read_text()))

    def test_native_and_desktop_profiles_are_identical_for_sync(self):
        for path in LAYOUTS.glob("*.json"):
            with self.subTest(path=path):
                self.assertEqual(path.read_bytes(), (ROOT / "Keyboards" / path.name).read_bytes())


if __name__ == "__main__":
    unittest.main()

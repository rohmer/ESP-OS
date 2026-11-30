"""ESP-OS hooks preserve upstream UI layout and reject unsupported changes."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest


HERE = Path(__file__).resolve()
SPEC = importlib.util.spec_from_file_location(
    'espos_prepare_editor_adapter', HERE.parents[1] / 'Adapter/Prepare.py')
PREPARE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PREPARE)

MAIN = '''#include <filesystem>
// An upstream improvement that the consumer must retain.
void unused() {}
    bool smoke=false, languageModels=false, themeGallery=false, runScreen=false, piLinux=false;std::string initialProject;
        else if(argument.rfind("--",0)!=0)initialProject=argument;
    if (interactive)
    {
        uiWindow.EnableSessionPersistence();
    }
    if(!initialProject.empty()) {
        uiWindow.MenuAction("recent:"+initialProject);
        uiWindow.MenuAction("fit-canvas");
    } else if(interactive && !lv_obj_get_child_count(lv_layer_top()))uiWindow.MenuAction("welcome");
'''
UI = '''#include "UI.h"
// Keep all keyboard/model code unchanged.
void UI::MenuAction(const std::string& action) {
    if (action == "undo") Undo();
    else if (action == "redo") Redo();
}
'''
MENUS = '''#include "UI.h"
    if (name == "File") {
        add("Save project as...", "save-as", "Ctrl+Shift+S", !fileDialog);
        separator(); add("Exit", "exit");
    } else if (name == "Recent projects") {
        // Upstream recent-project behavior.
    }
'''


class EditorAdapterTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='editor-adapter-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.source = self.root / 'upstream'
        self.output = self.root / 'generated'
        for relative, text in zip(PREPARE.FILES, (MAIN, UI, MENUS)):
            path = self.source / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding='utf-8')
        (self.source / 'UICreator/Windows/UI.h').write_text(
            '#pragma once\nclass UI { int original_member; };\n', encoding='utf-8')

    def source_hashes(self):
        return {p.relative_to(self.source).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                for p in self.source.rglob('*') if p.is_file()}

    def output_state(self):
        return {p.name: (p.read_bytes(), p.stat().st_mtime_ns)
                for p in self.output.iterdir() if p.is_file()}

    def test_free_context_hooks_keep_upstream_header_and_code_unchanged(self):
        before = self.source_hashes()
        manifest = PREPARE.prepare(self.source, self.output)
        self.assertEqual(before, self.source_hashes())
        self.assertEqual(set(p.name for p in self.output.iterdir()),
                         {'main.cpp', 'UI.cpp', 'Menus.cpp', 'adapter-manifest.json'})
        self.assertFalse((self.output / 'UI.h').exists())
        main = (self.output / 'main.cpp').read_text()
        ui = (self.output / 'UI.cpp').read_text()
        menus = (self.output / 'Menus.cpp').read_text()
        self.assertIn('An upstream improvement', main)
        self.assertIn('Keep all keyboard/model code unchanged', ui)
        self.assertIn('Upstream recent-project behavior', menus)
        self.assertIn('--espos-send-and-exit', main)
        self.assertIn('uiWindow.ApplyDocument(ESPOSEditor::LoadDocument', main)
        self.assertIn('ESPOSEditor::SetProject', main)
        self.assertIn('FinishSelectionGesture();', ui)
        self.assertIn('ESPOSEditor::Send(ProjectDocument()', ui)
        self.assertIn('ESPOSEditor::Project().empty()', menus)
        self.assertNotIn('UI::SetESPOSProject', ui)
        self.assertEqual(manifest['inputs'], {name: before[name] for name in PREPARE.FILES})
        for name, expected in manifest['outputs'].items():
            self.assertEqual(hashlib.sha256((self.output / name).read_bytes()).hexdigest(), expected)

    def test_repeated_preparation_retains_all_output_timestamps(self):
        PREPARE.prepare(self.source, self.output)
        before = self.output_state()
        PREPARE.prepare(self.source, self.output)
        self.assertEqual(before, self.output_state())

    def test_late_missing_anchor_preserves_every_previously_generated_file(self):
        PREPARE.prepare(self.source, self.output)
        before = self.output_state()
        menus = self.source / 'UICreator/Windows/Menus.cpp'
        menus.write_text(MENUS.replace('add("Save project as..."', 'add("Save a copy"'))
        with self.assertRaisesRegex(ValueError, 'Unsupported upstream editor integration point'):
            PREPARE.prepare(self.source, self.output)
        self.assertEqual(before, self.output_state())

    def test_missing_anchor_on_fresh_source_does_not_create_output(self):
        path = self.source / 'UICreator/main.cpp'
        path.write_text(MAIN.replace('piLinux=false;', 'piLinux=true;'))
        with self.assertRaises(ValueError):
            PREPARE.prepare(self.source, self.output)
        self.assertFalse(self.output.exists())

    def test_duplicate_anchor_is_rejected_instead_of_patching_wrong_function(self):
        path = self.source / 'UICreator/Windows/UI.cpp'
        with path.open('a') as stream:
            stream.write('    else if (action == "redo") Redo();\n')
        with self.assertRaisesRegex(ValueError, 'expected exactly one'):
            PREPARE.prepare(self.source, self.output)
        self.assertFalse(self.output.exists())

    def test_output_cannot_modify_the_upstream_checkout_or_its_ancestor(self):
        before = self.source_hashes()
        for path in (self.source, self.source / 'build', self.root):
            with self.subTest(path=path), self.assertRaisesRegex(ValueError, 'outside'):
                PREPARE.prepare(self.source, path)
        self.assertEqual(before, self.source_hashes())

    def test_new_upstream_content_is_used_on_next_prepare(self):
        PREPARE.prepare(self.source, self.output)
        before = self.output_state()
        path = self.source / 'UICreator/Windows/UI.cpp'
        with path.open('a') as stream:
            stream.write('// Fresh upstream fix must be present in the next build.\n')
        PREPARE.prepare(self.source, self.output)
        self.assertIn('Fresh upstream fix', (self.output / 'UI.cpp').read_text())
        self.assertEqual(before['main.cpp'], self.output_state()['main.cpp'])
        self.assertEqual(before['Menus.cpp'], self.output_state()['Menus.cpp'])
        self.assertNotEqual(before['adapter-manifest.json'][0],
                            self.output_state()['adapter-manifest.json'][0])

    def test_real_git_checkout_is_supported_when_available(self):
        default = HERE.parents[4] / 'third_party/LVGL_UI_Creator'
        actual = Path(os.environ.get('ESPOS_EDITOR_UPSTREAM_SOURCE', str(default)))
        if not (actual / 'UICreator/main.cpp').is_file():
            self.skipTest('Upstream checkout is not initialized')
        before = {name: hashlib.sha256((actual / name).read_bytes()).hexdigest()
                  for name in PREPARE.FILES}
        manifest = PREPARE.prepare(actual, self.output)
        self.assertEqual(manifest['inputs'], before)
        self.assertEqual(before, {name: hashlib.sha256((actual / name).read_bytes()).hexdigest()
                                  for name in PREPARE.FILES})
        self.assertEqual(json.loads((self.output / 'adapter-manifest.json').read_text()), manifest)


if __name__ == '__main__':
    unittest.main()

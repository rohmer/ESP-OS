"""Runtime publication, preservation and Git source attribution contracts."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / 'Stage.py'
SPEC = importlib.util.spec_from_file_location('espos_editor_stage', SCRIPT)
STAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STAGE)


class StageTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='editor-stage-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.source = self.root / 'source'
        self.build = self.root / 'build'
        self.binaries = self.build / 'bin'
        self.bundle = self.root / 'integration'
        self.runtime = self.root / 'runtime'
        self.put(self.source / 'LICENSE', b'editor license')
        self.put(self.source / 'Packaging/THIRD_PARTY_NOTICES.md', b'upstream notices')
        self.put(self.bundle / 'licenses/dependency/LICENSE', b'local dependency license')
        for name in STAGE.REQUIRED_EXECUTABLES:
            self.put(self.binaries / name, ('built ' + name).encode())
        self.put(self.binaries / 'SDL3.dll', b'original SDL')
        for name in STAGE.ASSET_DIRECTORIES:
            self.put(self.binaries / name / 'asset.txt', ('asset ' + name).encode())

    @staticmethod
    def put(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def publish(self, **kwargs):
        arguments = {'bundle_root': self.bundle}
        arguments.update(kwargs)
        with contextlib.redirect_stdout(io.StringIO()):
            return STAGE.stage(self.source, self.build, self.runtime, **arguments)

    def snapshot(self):
        return {p.relative_to(self.runtime).as_posix(): (p.read_bytes(), p.stat().st_mtime_ns)
                for p in self.runtime.rglob('*') if p.is_file()}

    def assert_manifest(self):
        manifest = json.loads((self.runtime / 'runtime-manifest.json').read_text())
        for item in manifest['files']:
            path = self.runtime / item['path']
            self.assertEqual(path.stat().st_size, item['bytes'])
            self.assertEqual(STAGE.digest(path), item['sha256'])
        self.assertFalse(list(self.runtime.rglob('.stage-*')))
        return manifest

    def test_fresh_stage_from_independent_source_and_exact_inventory(self):
        self.assertFalse((self.source / 'ESPOSBundle').exists())
        manifest = self.publish()
        self.assertEqual(manifest, self.assert_manifest())
        self.assertNotIn('upstream', manifest)
        self.assertEqual((self.runtime / 'UICreator.exe').read_bytes(), b'built UICreator.exe')
        self.assertEqual((self.runtime / 'licenses/dependency/LICENSE').read_bytes(), b'local dependency license')
        self.assertEqual((self.runtime / 'licenses/LVGL_UI_Creator-LICENSE').read_bytes(), b'editor license')

    def test_unchanged_build_retains_file_and_manifest_timestamps(self):
        self.publish()
        before = self.snapshot()
        self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_adapter_provenance_is_published_and_invalid_metadata_preserves_runtime(self):
        description = {'format': 1, 'firmware_runtime': 'ESP-OS Grasp-aware deployment adapter',
                       'files': {'Adapter/Prepare.py': 'abc123'}}
        self.put(self.binaries / 'espos-adapter.json', json.dumps(description).encode())
        manifest = self.publish()
        self.assertEqual(manifest['espos_adapter'], description)
        self.assertEqual(json.loads((self.runtime / 'espos-adapter.json').read_text()), description)
        self.assert_manifest()
        before = self.snapshot()
        self.put(self.binaries / 'espos-adapter.json', b'{"format": 2}')
        with self.assertRaisesRegex(ValueError, 'Unsupported ESP-OS'):
            self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_asset_binary_and_viewer_updates_preserve_unknown_files(self):
        self.publish()
        self.put(self.runtime / 'user-layout.json', b'custom user data')
        self.put(self.binaries / 'fonts/asset.txt', b'updated font')
        self.put(self.binaries / 'UICreator.exe', b'updated executable')
        self.put(self.binaries / 'UICreatorViewer.exe', b'viewer')
        self.put(self.binaries / 'LVGLProtobufDisplay.dll', b'viewer DLL')
        self.publish()
        self.assertEqual((self.runtime / 'fonts/asset.txt').read_bytes(), b'updated font')
        self.assertEqual((self.runtime / 'UICreator.exe').read_bytes(), b'updated executable')
        self.assertEqual((self.runtime / 'UICreatorViewer.exe').read_bytes(), b'viewer')
        self.assertEqual((self.runtime / 'user-layout.json').read_bytes(), b'custom user data')
        self.assert_manifest()

    def test_missing_executable_asset_or_notice_preserves_complete_runtime(self):
        self.publish()
        before = self.snapshot()
        missing = (self.binaries / 'UICreatorCodeGen.exe', self.binaries / 'SDL3.dll',
                   self.binaries / 'fonts',
                   self.source / 'Packaging/THIRD_PARTY_NOTICES.md',
                   self.bundle / 'licenses')
        for path in missing:
            with self.subTest(path=path):
                saved = path.with_name(path.name + '.saved')
                path.rename(saved)
                try:
                    with self.assertRaises(ValueError):
                        self.publish()
                    self.assertEqual(self.snapshot(), before)
                finally:
                    saved.rename(path)

    def test_failed_preflight_does_not_create_runtime(self):
        (self.binaries / 'UICreatorCodeGen.exe').unlink()
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.runtime.exists())

    def test_viewer_without_its_display_dll_preserves_runtime(self):
        self.publish()
        before = self.snapshot()
        self.put(self.binaries / 'UICreator.exe', b'new editor')
        self.put(self.binaries / 'UICreatorViewer.exe', b'new viewer')
        with self.assertRaisesRegex(ValueError, 'LVGLProtobufDisplay.dll'):
            self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_configuration_specific_binaries_and_crt_override(self):
        configured = self.build / 'Release' / 'bin'
        configured.parent.mkdir()
        self.binaries.rename(configured)
        crt = self.root / 'crt'
        self.put(crt / 'SDL3.dll', b'CRT override fixture')
        self.publish(binaries=configured, crt=crt)
        self.assertEqual((self.runtime / 'SDL3.dll').read_bytes(), b'CRT override fixture')
        self.assert_manifest()

    def test_runtime_cannot_replace_source_build_or_ancestor(self):
        for target in (self.source, self.build, self.binaries, self.root):
            with self.subTest(target=target), self.assertRaises(ValueError):
                STAGE.stage(self.source, self.build, target, bundle_root=self.bundle)

    def test_redirected_destination_is_rejected_before_any_update(self):
        self.publish()
        before = self.snapshot()
        outside = self.root / 'outside'
        outside.mkdir()
        real_resolve = Path.resolve
        redirected = self.runtime / 'fonts/asset.txt'

        def resolve(path, *args, **kwargs):
            if path == redirected:
                return outside / 'asset.txt'
            return real_resolve(path, *args, **kwargs)

        with patch.object(Path, 'resolve', new=resolve), self.assertRaisesRegex(ValueError, 'redirects'):
            self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_locked_exe_and_dll_images_are_retained_and_updated(self):
        self.publish()
        for name in ('UICreator.exe', 'SDL3.dll'):
            self.put(self.binaries / name, ('new ' + name).encode())
        locked = {self.runtime / 'UICreator.exe', self.runtime / 'SDL3.dll'}
        attempted = set()
        real_replace = Path.replace

        def replace(path, target):
            target = Path(target)
            if target in locked and target not in attempted:
                attempted.add(target)
                raise PermissionError('simulated mapped image')
            return real_replace(path, target)

        with patch.object(Path, 'replace', new=replace):
            self.publish()
        self.assertEqual(attempted, locked)
        for name in ('UICreator.exe', 'SDL3.dll'):
            path = self.runtime / name
            retained = list(self.runtime.glob(path.stem + '.previous-*' + path.suffix))
            self.assertEqual(len(retained), 1)
            self.assertEqual(path.read_bytes(), ('new ' + name).encode())
        self.assertEqual(next(self.runtime.glob('UICreator.previous-*.exe')).read_bytes(), b'built UICreator.exe')
        self.assertEqual(next(self.runtime.glob('SDL3.previous-*.dll')).read_bytes(), b'original SDL')
        self.assert_manifest()

    def test_unreplaceable_dll_rolls_back_prior_binary_changes(self):
        self.publish()
        before = self.snapshot()
        self.put(self.binaries / 'UICreator.exe', b'new editor')
        self.put(self.binaries / 'SDL3.dll', b'new DLL')
        locked = self.runtime / 'SDL3.dll'
        real_replace, real_rename = Path.replace, Path.rename

        def replace(path, target):
            if Path(target) == locked:
                raise PermissionError('file cannot be replaced')
            return real_replace(path, target)

        def rename(path, target):
            if path == locked:
                raise PermissionError('file cannot be renamed')
            return real_rename(path, target)

        with patch.object(Path, 'replace', new=replace), patch.object(Path, 'rename', new=rename):
            with self.assertRaises(PermissionError):
                self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_manifest_publication_failure_rolls_back_runtime(self):
        self.publish()
        before = self.snapshot()
        self.put(self.binaries / 'UICreator.exe', b'new editor')
        self.put(self.binaries / 'UICreatorViewer.exe', b'new optional tool')
        self.put(self.binaries / 'LVGLProtobufDisplay.dll', b'viewer DLL')
        real_replace = Path.replace

        def replace(path, target):
            if Path(target) == self.runtime / 'runtime-manifest.json':
                raise PermissionError('locked inventory')
            return real_replace(path, target)

        with patch.object(Path, 'replace', new=replace), self.assertRaises(PermissionError):
            self.publish()
        self.assertEqual(self.snapshot(), before)

    def test_snapshot_does_not_use_ancestor_git_repository(self):
        with patch.object(STAGE, '_git', side_effect=AssertionError('ancestor Git queried')):
            self.assertIsNone(STAGE.source_provenance(self.source))

    def test_misdirected_git_administration_is_rejected(self):
        (self.source / '.git').mkdir()
        with patch.object(STAGE, '_git', return_value=str(self.root)):
            with self.assertRaisesRegex(ValueError, 'not its own Git repository'):
                self.publish()
        self.assertFalse(self.runtime.exists())

    @unittest.skipUnless(shutil.which('git'), 'Git is required for provenance verification')
    def test_real_own_git_source_revision_and_dirty_state_are_recorded(self):
        def git(*arguments):
            result = subprocess.run(['git', '-c', 'core.hooksPath=NUL', '-C', str(self.source), *arguments],
                                    capture_output=True, text=True, check=True)
            return result.stdout.strip()

        git('init', '-b', 'Master')
        git('config', 'core.autocrlf', 'false')
        git('remote', 'add', 'origin', 'https://example.invalid/editor.git')
        git('add', '.')
        git('-c', 'user.name=Stage tests', '-c', 'user.email=stage@example.invalid',
            '-c', 'commit.gpgsign=false', 'commit', '-m', 'fixture')
        revision = git('rev-parse', 'HEAD')
        manifest = self.publish()
        self.assertEqual(manifest['upstream'], {
            'repository': 'https://example.invalid/editor.git', 'branch': 'Master',
            'revision': revision, 'dirty': False,
        })
        self.put(self.source / 'LICENSE', b'edited license')
        self.assertTrue(self.publish()['upstream']['dirty'])


if __name__ == '__main__':
    unittest.main()

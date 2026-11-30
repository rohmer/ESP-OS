"""Source updates use isolated local Git repositories; no network is needed."""
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock


BUNDLE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('espos_editor_source', BUNDLE / 'Source.py')
source = importlib.util.module_from_spec(spec)
spec.loader.exec_module(source)


class SourceCheckoutTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='espos-editor-source-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.firmware = self.root / 'firmware'
        self.firmware.mkdir()
        self.origin = self.root / 'origin'
        self.origin.mkdir()
        source.git(self.origin, 'init', '--initial-branch=Master')
        self.identity(self.origin)
        self.commit('README.md', 'first version\n')
        self.checkout = self.firmware / 'third_party/LVGL_UI_Creator'

    def identity(self, repository):
        source.git(repository, 'config', 'user.name', 'Source fixture')
        source.git(repository, 'config', 'user.email', 'fixture@example.invalid')
        source.git(repository, 'config', 'commit.gpgsign', 'false')

    def commit(self, name, data):
        path = self.origin / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data, encoding='utf-8')
        source.git(self.origin, 'add', name)
        source.git(self.origin, 'commit', '-m', 'fixture source revision')
        return source.git(self.origin, 'rev-parse', 'HEAD')

    def prepare(self, update=True, **overrides):
        options = dict(firmware_root=self.firmware, repository=str(self.origin), branch='Master', update=update)
        options.update(overrides)
        return source.prepare_source(**options)

    def test_initial_clone_and_fast_forward_update(self):
        first = self.prepare()
        self.assertEqual(first['revision'], source.git(self.origin, 'rev-parse', 'HEAD'))
        self.assertEqual(Path(first['root']), self.checkout.resolve())
        self.assertTrue((self.checkout / '.git').is_dir())
        latest = self.commit('README.md', 'second version\n')
        updated = self.prepare()
        self.assertEqual(updated['revision'], latest)
        self.assertEqual((self.checkout / 'README.md').read_text(), 'second version\n')

    def test_offline_never_fetches_or_advances_checkout(self):
        first = self.prepare()
        self.commit('README.md', 'not fetched\n')
        actual_git = source.git
        calls = []

        def record(directory, *args):
            calls.append(args)
            return actual_git(directory, *args)

        with mock.patch.object(source, 'git', side_effect=record):
            offline = self.prepare(update=False)
        self.assertEqual(offline['revision'], first['revision'])
        self.assertFalse(any(command[0] in ('fetch', 'clone', 'merge') for command in calls))

    def test_offline_missing_checkout_fails_without_creating_directories(self):
        with self.assertRaisesRegex(source.SourceError, 'missing'):
            self.prepare(update=False)
        self.assertFalse((self.firmware / 'third_party').exists())

    def test_tracked_changes_and_untracked_files_are_preserved(self):
        first = self.prepare()
        self.commit('README.md', 'remote newer\n')
        for name in ('README.md', 'my-local-work.txt'):
            path = self.checkout / name
            original = path.read_bytes() if path.exists() else None
            path.write_bytes(b'local changes must survive\n')
            with self.subTest(name=name), self.assertRaisesRegex(source.SourceError, 'local changes or untracked'):
                self.prepare()
            self.assertEqual(path.read_bytes(), b'local changes must survive\n')
            self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), first['revision'])
            if original is None:
                path.unlink()
            else:
                path.write_bytes(original)

    def test_wrong_origin_and_branch_are_rejected(self):
        self.prepare()
        source.git(self.checkout, 'remote', 'set-url', 'origin', str(self.root / 'unrelated'))
        with self.assertRaisesRegex(source.SourceError, 'origin'):
            self.prepare()
        source.git(self.checkout, 'remote', 'set-url', 'origin', str(self.origin))
        source.git(self.checkout, 'switch', '-c', 'my-feature')
        with self.assertRaisesRegex(source.SourceError, 'configured branch'):
            self.prepare()

    def test_local_commits_and_remote_divergence_preserve_head(self):
        self.prepare()
        self.identity(self.checkout)
        (self.checkout / 'local.txt').write_text('keep local commit\n')
        source.git(self.checkout, 'add', 'local.txt')
        source.git(self.checkout, 'commit', '-m', 'local work')
        local_head = source.git(self.checkout, 'rev-parse', 'HEAD')
        for divergent in (False, True):
            if divergent:
                self.commit('remote.txt', 'divergent upstream work\n')
            with self.subTest(divergent=divergent), self.assertRaisesRegex(source.SourceError, 'local or divergent commits'):
                self.prepare()
            self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), local_head)
            self.assertEqual((self.checkout / 'local.txt').read_text(), 'keep local commit\n')

    def test_new_upstream_file_cannot_replace_ignored_local_file(self):
        self.commit('.gitignore', 'future.txt\n')
        first = self.prepare()
        local = self.checkout / 'future.txt'
        local.write_text('private local file\n')
        (self.origin / 'future.txt').write_text('incoming tracked file\n')
        source.git(self.origin, 'add', '--force', 'future.txt')
        source.git(self.origin, 'commit', '-m', 'track formerly ignored source')
        with self.assertRaisesRegex(source.SourceError, 'ignored local file'):
            self.prepare()
        self.assertEqual(local.read_text(), 'private local file\n')
        self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), first['revision'])

    def test_ignored_file_protection_preserves_leading_path_whitespace(self):
        self.commit('.gitignore', ' future.txt\n')
        first = self.prepare()
        local = self.checkout / ' future.txt'
        local.write_text('private file with leading space\n')
        (self.origin / ' future.txt').write_text('incoming source file\n')
        source.git(self.origin, 'add', '--force', ' future.txt')
        source.git(self.origin, 'commit', '-m', 'track source path with leading whitespace')
        with self.assertRaisesRegex(source.SourceError, 'ignored local file'):
            self.prepare()
        self.assertEqual(local.read_text(), 'private file with leading space\n')
        self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), first['revision'])

    def test_upstream_rename_cannot_replace_ignored_local_file(self):
        self.commit('.gitignore', 'renamed.txt\n')
        first = self.prepare()
        local = self.checkout / 'renamed.txt'
        local.write_text('private ignored file\n')
        source.git(self.origin, 'mv', '--force', 'README.md', 'renamed.txt')
        source.git(self.origin, 'commit', '-m', 'rename tracked source into ignored destination')
        self.assertIn('R100', source.git(self.origin, 'diff', '--name-status', 'HEAD~1', 'HEAD'))
        with self.assertRaisesRegex(source.SourceError, 'ignored local file'):
            self.prepare()
        self.assertEqual(local.read_text(), 'private ignored file\n')
        self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), first['revision'])
        self.assertTrue((self.checkout / 'README.md').is_file())

    def test_ancestor_repository_is_never_used_as_editor_checkout(self):
        source.git(self.firmware, 'init', '--initial-branch=Master')
        self.checkout.mkdir(parents=True)
        sentinel = self.checkout / 'local-copy.txt'
        sentinel.write_text('unowned copied source\n')
        with self.assertRaisesRegex(source.SourceError, 'independent Git checkout'):
            self.prepare()
        self.assertEqual(sentinel.read_text(), 'unowned copied source\n')
        self.assertFalse((self.checkout / '.git').exists())

    def test_path_escapes_are_rejected_before_clone(self):
        for path in ('../outside', '/outside', 'C:/outside', 'third_party/../outside',
                     'third_party\\..\\outside', '.', 'third_party/.git', 'third_party//empty'):
            with self.subTest(path=path), self.assertRaises(source.SourceError):
                self.prepare(checkout_directory=path)
        self.assertFalse((self.firmware / 'third_party').exists())

    def test_checkout_symlink_is_rejected(self):
        outside = self.root / 'unowned'
        outside.mkdir()
        (self.firmware / 'third_party').mkdir()
        try:
            self.checkout.symlink_to(outside, target_is_directory=True)
        except OSError:
            self.skipTest('Creating symlinks is unavailable on this host')
        with self.assertRaisesRegex(source.SourceError, 'redirects'):
            self.prepare()
        self.assertEqual(list(outside.iterdir()), [])

    @unittest.skipUnless(os.name == 'nt', 'Windows junction ownership test')
    def test_windows_junction_is_rejected_without_following_it(self):
        import _winapi
        outside = self.root / 'unowned-junction-target'
        outside.mkdir()
        (self.firmware / 'third_party').mkdir()
        _winapi.CreateJunction(str(outside), str(self.checkout))
        with self.assertRaisesRegex(source.SourceError, 'redirects'):
            self.prepare()
        self.assertEqual(list(outside.iterdir()), [])

    def test_inherited_git_context_cannot_redirect_source_operations(self):
        with mock.patch.dict(os.environ, {'GIT_DIR': str(self.root / 'unowned.git'),
                                         'GIT_WORK_TREE': str(self.root / 'unowned-worktree')}):
            result = self.prepare()
        self.assertEqual(result['revision'], source.git(self.origin, 'rev-parse', 'HEAD'))
        self.assertFalse((self.root / 'unowned.git').exists())
        self.assertFalse((self.root / 'unowned-worktree').exists())

    def test_concurrent_destination_is_preserved_instead_of_published_over(self):
        actual_git = source.git

        def another_checkout(directory, *args):
            result = actual_git(directory, *args)
            if 'clone' in args:
                self.checkout.mkdir()
                (self.checkout / 'other-build.txt').write_text('preserve concurrent work\n')
            return result

        with mock.patch.object(source, 'git', side_effect=another_checkout):
            with self.assertRaisesRegex(source.SourceError, 'appeared while cloning'):
                self.prepare()
        self.assertEqual((self.checkout / 'other-build.txt').read_text(), 'preserve concurrent work\n')
        self.assertFalse((self.checkout / '.git').exists())

    def test_failed_network_clone_never_publishes_partial_checkout(self):
        actual_git = source.git

        def fail_clone(directory, *args):
            if 'clone' in args:
                pending = Path(args[-1])
                pending.mkdir()
                (pending / 'partial.txt').write_text('incomplete clone\n')
                raise source.SourceError('simulated unavailable upstream')
            return actual_git(directory, *args)

        with mock.patch.object(source, 'git', side_effect=fail_clone):
            with self.assertRaisesRegex(source.SourceError, 'unavailable upstream'):
                self.prepare()
        self.assertFalse(self.checkout.exists())
        self.assertEqual(list(self.checkout.parent.iterdir()), [])

    def test_update_fetch_failure_preserves_existing_files_and_commit(self):
        first = self.prepare()
        before = (self.checkout / 'README.md').read_bytes()
        actual_git = source.git

        def fail_fetch(directory, *args):
            if args[0] == 'fetch':
                raise source.SourceError('simulated network fetch failure')
            return actual_git(directory, *args)

        with mock.patch.object(source, 'git', side_effect=fail_fetch):
            with self.assertRaisesRegex(source.SourceError, 'network fetch failure'):
                self.prepare()
        self.assertEqual(source.git(self.checkout, 'rev-parse', 'HEAD'), first['revision'])
        self.assertEqual((self.checkout / 'README.md').read_bytes(), before)

    def test_cli_config_accepts_only_https_github_repositories(self):
        config = json.loads((BUNDLE / 'upstream.json').read_text())
        path = self.root / 'upstream.json'
        for repository in ('file:///some/local/repository', 'https://example.com/user/repo.git',
                           'https://user:password@github.com/user/repo.git',
                           'https://github.com/user/repo.git?extra=1'):
            config['repository'] = repository
            path.write_text(json.dumps(config))
            with self.subTest(repository=repository), self.assertRaises(source.SourceError):
                source.load_configuration(path)
        self.assertEqual(source.load_configuration(BUNDLE / 'upstream.json')['branch'], 'Master')

    def test_malformed_configuration_reports_a_clear_error(self):
        path = self.root / 'invalid-upstream.json'
        for value in ([], {'format': 2}, {'format': 1, 'repository': None},
                      {'format': 1, 'repository': 'https://github.com/owner/repo.git',
                       'branch': '', 'checkout_directory': 'third_party/editor'}):
            path.write_text(json.dumps(value))
            with self.subTest(value=value), self.assertRaises(source.SourceError):
                source.load_configuration(path)


if __name__ == '__main__':
    unittest.main()

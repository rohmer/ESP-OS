"""Exercise the pinned dependency bootstrap against real, offline Git repos.

Run with: python -m unittest discover -s tests/python -p test_advanced_keyboard_setup.py -v
No GitHub access or user Git configuration is needed. Each checkout advertises
the production origin URL and locally remaps that exact URL to its test upstream.
"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


SETUP = Path(__file__).resolve().parents[2] / "tools/setup_advanced_keyboard.py"
REPOSITORY = "https://github.com/rohmer/AdvancedKeyboard.git"


class GitFixture:
    def __init__(self, register_cleanup):
        self.temporary = tempfile.TemporaryDirectory(prefix="ak setup ")
        register_cleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.project = self.root / "generated project"
        self.upstream = self.root / "offline upstream"
        self.checkout = self.project / "third_party/AdvancedKeyboard"
        self.project.mkdir()
        self.upstream.mkdir()
        global_config = self.root / "empty-gitconfig"
        # Windows sandbox temporary paths can exceed MAX_PATH. This config is
        # private to the fixture and is also inherited by the helper's Git calls.
        global_config.write_text("[core]\n\tlongpaths = true\n\tautocrlf = false\n", encoding="utf-8")
        self.environment = {
            **os.environ,
            "GIT_CONFIG_NOSYSTEM": "1",
            "GIT_CONFIG_GLOBAL": str(global_config),
            "GIT_TERMINAL_PROMPT": "0",
            "GIT_AUTHOR_NAME": "ESP-OS Test",
            "GIT_AUTHOR_EMAIL": "test@example.invalid",
            "GIT_COMMITTER_NAME": "ESP-OS Test",
            "GIT_COMMITTER_EMAIL": "test@example.invalid",
        }
        self.git(self.upstream, "init", "--initial-branch=main")
        self.git(self.upstream, "config", "core.autocrlf", "false")
        self.write_sources(self.upstream, "old")
        self.git(self.upstream, "add", ".")
        self.git(self.upstream, "commit", "-m", "Initial dependency")
        self.old_revision = self.git(self.upstream, "rev-parse", "HEAD")
        self.git(self.root, "clone", str(self.upstream), str(self.checkout))
        self.git(self.checkout, "config", "core.autocrlf", "false")
        self.git(self.checkout, "remote", "set-url", "origin", REPOSITORY)
        # Fetches still pass the locked production URL to real Git, which
        # resolves it to this isolated local upstream instead of the network.
        self.git(self.checkout, "config", "url." + self.upstream.as_uri() + ".insteadOf", REPOSITORY)
        (self.project / "espos.yaml").write_text("espos:\n  profile: full\n", encoding="utf-8")
        self.revision = self.old_revision
        self.write_lock()

    @staticmethod
    def write_sources(root, value):
        for relative in ("src/PredictionModel.cpp", "include/lv_advanced_keyboard.h"):
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("// " + value + "\n", encoding="utf-8")

    def git(self, root, *arguments):
        result = subprocess.run(
            ["git", "-C", str(root), *arguments],
            env=self.environment, capture_output=True, text=True, timeout=20)
        if result.returncode:
            raise AssertionError(f"git {arguments!r} failed:\n{result.stdout}\n{result.stderr}")
        return result.stdout.strip()

    def write_lock(self, path="third_party/AdvancedKeyboard"):
        (self.project / "advanced-keyboard.lock.json").write_text(json.dumps({
            "version": 1,
            "repository": REPOSITORY,
            "revision": self.revision,
            "paths": {"creator": "3rdParty/AdvancedKeyboard", "espos": path},
        }), encoding="utf-8")

    def advance(self, available_locally=True):
        self.write_sources(self.upstream, "new")
        self.git(self.upstream, "add", ".")
        self.git(self.upstream, "commit", "-m", "Updated dependency")
        self.revision = self.git(self.upstream, "rev-parse", "HEAD")
        if available_locally:
            self.git(self.checkout, "fetch", "origin")
        self.write_lock()

    def run(self, *arguments):
        return subprocess.run(
            [sys.executable, str(SETUP), "--project-root", str(self.project),
             "--kind", "espos", *arguments],
            env=self.environment, cwd=self.root, capture_output=True, text=True, timeout=30)

    def snapshot(self):
        return {
            "head": self.git(self.checkout, "rev-parse", "HEAD"),
            "head_file": (self.checkout / ".git/HEAD").read_bytes(),
            "config": (self.checkout / ".git/config").read_bytes(),
            "refs": self.git(self.checkout, "for-each-ref", "--format=%(refname) %(objectname)"),
            "status": self.git(self.checkout, "status", "--porcelain", "--untracked-files=all"),
            "files": {path.relative_to(self.checkout).as_posix(): path.read_bytes()
                      for path in self.checkout.rglob("*")
                      if path.is_file() and ".git" not in path.relative_to(self.checkout).parts},
        }


@unittest.skipUnless(shutil.which("git"), "Git is required")
class AdvancedKeyboardSetupTests(unittest.TestCase):
    def setUp(self):
        self.fixture = GitFixture(self.addCleanup)

    def assert_success(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assert_rejected_unchanged(self, *arguments):
        before = self.fixture.snapshot()
        result = self.fixture.run(*arguments)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.fixture.snapshot(), before)
        return result

    def test_init_updates_clean_checkout_to_local_pin_without_fetch(self):
        fixture = self.fixture
        fixture.advance()
        # Removing the offline remote proves an already available commit does
        # not need a fetch, even if the original repository is unavailable.
        fixture.upstream.rename(fixture.root / "unavailable upstream")
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.git(fixture.checkout, "rev-parse", "HEAD"), fixture.revision)
        self.assertEqual((fixture.checkout / ".git/HEAD").read_text().strip(), fixture.revision)
        self.assertEqual(fixture.git(fixture.checkout, "rev-parse", "refs/heads/main"), fixture.old_revision)
        self.assertEqual(fixture.git(fixture.checkout, "status", "--porcelain"), "")
        self.assertIn("// new", (fixture.checkout / "src/PredictionModel.cpp").read_text())

    def test_init_fetches_missing_pin_from_verified_locked_repository(self):
        fixture = self.fixture
        fixture.advance(available_locally=False)
        before = fixture.git(fixture.checkout, "rev-parse", "HEAD")
        self.assertEqual(before, fixture.old_revision)
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.git(fixture.checkout, "rev-parse", "HEAD"), fixture.revision)
        self.assertEqual(fixture.git(fixture.checkout, "status", "--porcelain"), "")

    def test_init_clones_missing_destination_at_exact_pin(self):
        fixture = self.fixture
        fixture.advance()
        fixture.write_lock("third_party/new checkout")
        # A missing checkout has no local config yet, so provide the same
        # offline URL rewrite in this test's private global Git config.
        with Path(fixture.environment["GIT_CONFIG_GLOBAL"]).open("a", encoding="utf-8") as stream:
            stream.write('\n[url "' + fixture.upstream.as_uri() + '"]\n\tinsteadOf = ' + REPOSITORY + '\n')
        destination = fixture.project / "third_party/new checkout"
        self.assertFalse(destination.exists())
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.git(destination, "rev-parse", "HEAD"), fixture.revision)
        self.assertEqual((destination / ".git/HEAD").read_text().strip(), fixture.revision)
        self.assertEqual(fixture.git(destination, "status", "--porcelain"), "")

    def test_init_preserves_tracked_edits(self):
        fixture = self.fixture
        fixture.advance()
        (fixture.checkout / "src/PredictionModel.cpp").write_text("// local edits\n")
        self.assert_rejected_unchanged("--init")

    def test_failed_fetch_preserves_existing_checkout(self):
        fixture = self.fixture
        fixture.advance(available_locally=False)
        fixture.upstream.rename(fixture.root / "unavailable upstream")
        self.assert_rejected_unchanged("--init")

    def test_init_preserves_staged_edits(self):
        fixture = self.fixture
        fixture.advance()
        (fixture.checkout / "src/PredictionModel.cpp").write_text("// staged edits\n")
        fixture.git(fixture.checkout, "add", "src/PredictionModel.cpp")
        self.assert_rejected_unchanged("--init")

    def test_init_preserves_untracked_files(self):
        fixture = self.fixture
        fixture.advance()
        (fixture.checkout / "user-notes.txt").write_text("Preserve this file.\n")
        self.assert_rejected_unchanged("--init")

    def test_init_preserves_ignored_file_that_new_pin_would_track(self):
        fixture = self.fixture
        (fixture.upstream / "future-resource.txt").write_text("Upstream resource.\n")
        fixture.advance()
        (fixture.checkout / ".git/info/exclude").write_text("future-resource.txt\n")
        (fixture.checkout / "future-resource.txt").write_text("User-owned ignored resource.\n")
        self.assertEqual(fixture.git(fixture.checkout, "status", "--porcelain"), "")
        self.assert_rejected_unchanged("--init")

    def test_check_never_updates_outdated_checkout(self):
        self.fixture.advance()
        self.assert_rejected_unchanged("--check")

    def test_explicit_root_check_remains_strict_and_read_only(self):
        self.fixture.advance()
        self.assert_rejected_unchanged("--root", str(self.fixture.checkout), "--check")
        self.assert_rejected_unchanged("--root", str(self.fixture.checkout), "--init")

    def test_init_rejects_foreign_origin_without_switching(self):
        fixture = self.fixture
        fixture.advance()
        fixture.git(fixture.checkout, "remote", "set-url", "origin", "https://example.invalid/other.git")
        self.assert_rejected_unchanged("--init")

    def test_pin_already_current_is_idempotent(self):
        fixture = self.fixture
        before = fixture.snapshot()
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.snapshot(), before)
        self.assert_success(fixture.run("--check"))
        self.assertEqual(fixture.snapshot(), before)

    def test_init_rejects_an_ancestor_repository(self):
        fixture = self.fixture
        fixture.git(fixture.project, "init", "--initial-branch=main")
        (fixture.project / "sentinel.txt").write_text("parent repository\n")
        fixture.git(fixture.project, "add", "sentinel.txt")
        fixture.git(fixture.project, "commit", "-m", "Parent project")
        source_only = fixture.project / "source-only-dependency"
        fixture.write_sources(source_only, "source-only")
        fixture.write_lock("source-only-dependency")
        before = fixture.git(fixture.project, "status", "--porcelain", "--untracked-files=all")
        head = fixture.git(fixture.project, "rev-parse", "HEAD")
        result = fixture.run("--init")
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(fixture.git(fixture.project, "rev-parse", "HEAD"), head)
        self.assertEqual(fixture.git(fixture.project, "status", "--porcelain", "--untracked-files=all"), before)
        self.assertFalse((source_only / ".git").exists())

    def test_lock_cannot_escape_project_or_select_project_root(self):
        fixture = self.fixture
        for path in ("../outside", ".", "third_party/../../outside"):
            with self.subTest(path=path):
                fixture.write_lock(path)
                self.assert_rejected_unchanged("--init")


class AdvancedKeyboardRuntimeExportTests(unittest.TestCase):
    def test_runtime_copy_excludes_git_files_and_directories_but_keeps_provenance(self):
        spec = importlib.util.spec_from_file_location("advanced_keyboard_setup_runtime_test", SETUP)
        setup = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(setup)
        with tempfile.TemporaryDirectory(prefix="ak runtime export ") as directory:
            root = Path(directory)
            source, output = root / "source", root / "output"
            files = {
                "src/PredictionModel.cpp": "// checked-out source\n",
                "include/lv_advanced_keyboard.h": "// checked-out API\n",
                "cmake/dependency.cmake": "# checked-out build integration\n",
                "src/nested/.git": "gitdir: /private/modules/nested\n",
                "include/nested/.GIT": "gitdir: /private/modules/include\n",
                "cmake/nested/.git/config": "private Git configuration\n",
                "src/.gitmodules": "# tracked upstream submodule metadata\n",
                "src/.gitignore": "build/\n",
                "LICENSE": "license\n",
                "NOTICE.md": "upstream provenance\n",
            }
            for relative, contents in files.items():
                path = source / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(contents, encoding="utf-8")
            before = {path.relative_to(source): path.read_bytes() for path in source.rglob("*") if path.is_file()}
            copied = setup.copy_runtime(source, output)
            expected = {relative for relative in files if ".git" not in (part.casefold() for part in Path(relative).parts)}
            self.assertEqual(set(copied), expected)
            self.assertEqual({path.relative_to(output).as_posix() for path in output.rglob("*") if path.is_file()}, expected)
            self.assertEqual(before, {path.relative_to(source): path.read_bytes() for path in source.rglob("*") if path.is_file()})
            (source / "src/PredictionModel.cpp").write_text("// updated source\n", encoding="utf-8")
            self.assertEqual(set(setup.copy_runtime(source, output)), expected)
            self.assertEqual((output / "src/PredictionModel.cpp").read_text(), "// updated source\n")
            self.assertEqual((output / "NOTICE.md").read_text(), "upstream provenance\n")


if __name__ == "__main__":
    unittest.main()

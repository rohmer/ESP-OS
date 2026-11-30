"""Validate library setup using isolated offline Git repositories only."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


SETUP = Path(__file__).resolve().parents[2] / "tools/libraries/setup_libraries.py"


class GitFixture:
    def __init__(self, cleanup):
        temporary = tempfile.TemporaryDirectory(prefix="espos library setup ")
        cleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.project = self.root / "parent project"
        self.project.mkdir()
        self.config = self.root / "private-gitconfig"
        self.config.write_text("[core]\nlongpaths = true\nautocrlf = false\n[protocol \"file\"]\nallow = always\n", encoding="utf-8")
        self.environment = {
            **{key: value for key, value in os.environ.items() if not key.startswith("GIT_")},
            "GIT_CONFIG_NOSYSTEM": "1", "GIT_CONFIG_GLOBAL": str(self.config),
            "GIT_TERMINAL_PROMPT": "0", "GIT_OPTIONAL_LOCKS": "0",
            "GIT_AUTHOR_NAME": "ESP-OS Test", "GIT_AUTHOR_EMAIL": "test@example.invalid",
            "GIT_COMMITTER_NAME": "ESP-OS Test", "GIT_COMMITTER_EMAIL": "test@example.invalid",
        }
        self.git(self.project, "init", "--initial-branch=main")
        self.libraries, self.old, self.new = [], {}, {}
        for name in ("alpha", "beta"):
            upstream = self.root / ("upstream " + name)
            upstream.mkdir()
            self.git(upstream, "init", "--initial-branch=main")
            (upstream / "library.cpp").write_text("// old " + name + "\n", encoding="utf-8")
            (upstream / ".gitignore").write_text("future.txt\n", encoding="utf-8")
            self.git(upstream, "add", ".")
            self.git(upstream, "commit", "-m", "Initial library")
            self.old[name] = self.git(upstream, "rev-parse", "HEAD")
            (upstream / "library.cpp").write_text("// new " + name + "\n", encoding="utf-8")
            (upstream / "future.txt").write_text("upstream file\n", encoding="utf-8")
            self.git(upstream, "add", "-f", "library.cpp", "future.txt")
            self.git(upstream, "commit", "-m", "New upstream revision")
            self.new[name] = self.git(upstream, "rev-parse", "HEAD")
            repo = "ESP-OS-Test" + name.title()
            url = "https://github.com/rohmer/" + repo + ".git"
            self.git(self.root, "config", "--global", "url." + upstream.as_uri() + ".insteadOf", url)
            path = "ESPOS/components/" + name if name == "alpha" else "ESPOS/components/Drivers/Beta"
            self.libraries.append({"id": name, "repo": repo, "path": path})
            self.git(self.project, "submodule", "add", "--name", "library-" + name, url, path)
            self.git(self.checkout(name), "checkout", "--detach", self.old[name])
            self.git(self.project, "add", path)
        self.script = self.project / "ESPOS/tools/libraries/setup_libraries.py"
        self.script.parent.mkdir(parents=True)
        shutil.copyfile(SETUP, self.script)
        self.manifest = self.script.with_name("libraries.json")
        self.write_manifest()
        (self.project / "application.txt").write_text("parent-owned application\n", encoding="utf-8")
        self.git(self.project, "add", ".")
        self.git(self.project, "commit", "-m", "Pinned parent project")

    def git(self, root, *arguments):
        result = subprocess.run(["git", "-C", str(root), *arguments], env=self.environment,
                                capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise AssertionError(f"git {arguments!r} failed:\n{result.stdout}\n{result.stderr}")
        return result.stdout.strip()

    def checkout(self, name):
        return self.project / next(library["path"] for library in self.libraries if library["id"] == name)

    def write_manifest(self, libraries=None):
        self.manifest.write_text(json.dumps({
            "version": 1, "owner": "rohmer", "path_base": "workspace_root",
            "parent_repository": "https://github.com/rohmer/ESP-OS",
            "libraries": self.libraries if libraries is None else libraries,
        }), encoding="utf-8")

    def set_pin(self, name):
        relative = self.checkout(name).relative_to(self.project).as_posix()
        self.git(self.project, "update-index", "--cacheinfo", "160000," + self.new[name] + "," + relative)

    def run(self, *arguments, default=False):
        command = [sys.executable, str(self.script)]
        if not default:
            command.extend(("--root", str(self.project), "--manifest", str(self.manifest)))
        return subprocess.run([*command, *arguments], cwd=self.root, env=self.environment,
                              capture_output=True, text=True, timeout=45)

    def snapshot(self):
        # Include parent/module indexes, refs and config as well as worktrees.
        return {path.relative_to(self.project).as_posix(): path.read_bytes()
                for path in self.project.rglob("*") if path.is_file()}


@unittest.skipUnless(shutil.which("git"), "Git is required")
class LibrarySetupTests(unittest.TestCase):
    def setUp(self):
        self.fixture = GitFixture(self.addCleanup)

    def statuses(self, result):
        return {entry["id"]: entry for entry in json.loads(result.stdout)["libraries"]}

    def assert_success(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assert_rejected_unchanged(self, *arguments):
        before = self.fixture.snapshot()
        result = self.fixture.run(*arguments)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.fixture.snapshot(), before)
        return result

    def test_status_and_check_are_read_only_for_clean_gitlinks(self):
        fixture = self.fixture
        before = fixture.snapshot()
        for arguments in ((), ("--check",)):
            result = fixture.run(*arguments)
            self.assert_success(result)
            self.assertEqual(json.loads(result.stdout)["status"], "ready")
            self.assertEqual({entry["status"] for entry in self.statuses(result).values()}, {"clean"})
            self.assertEqual(fixture.snapshot(), before)

    def test_default_detection_uses_scripts_checkout_from_another_working_directory(self):
        result = self.fixture.run("--check", default=True)
        self.assert_success(result)
        self.assertEqual(Path(json.loads(result.stdout)["workspace_root"]), self.fixture.project)

    def test_missing_checkout_is_reported_then_initialized_at_parent_pin(self):
        fixture = self.fixture
        relative = fixture.checkout("alpha").relative_to(fixture.project).as_posix()
        fixture.git(fixture.project, "submodule", "deinit", "--", relative)
        result = self.assert_rejected_unchanged("--check")
        self.assertEqual(self.statuses(result)["alpha"]["status"], "missing")
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.git(fixture.checkout("alpha"), "rev-parse", "HEAD"), fixture.old["alpha"])
        self.assertNotEqual(fixture.old["alpha"], fixture.new["alpha"], "Fixture needs a newer remote branch")
        self.assert_success(fixture.run("--check"))

    def test_clean_mismatch_updates_to_index_pin_and_preserves_local_branch(self):
        fixture = self.fixture
        fixture.git(fixture.checkout("alpha"), "checkout", "-b", "local-development")
        fixture.set_pin("alpha")
        result = self.assert_rejected_unchanged("--check")
        entry = self.statuses(result)["alpha"]
        self.assertEqual((entry["status"], entry["expected"], entry["actual"]),
                         ("mismatched", fixture.new["alpha"], fixture.old["alpha"]))
        self.assert_success(fixture.run("--init"))
        self.assertEqual(fixture.git(fixture.checkout("alpha"), "rev-parse", "HEAD"), fixture.new["alpha"])
        self.assertEqual(fixture.git(fixture.checkout("alpha"), "rev-parse", "refs/heads/local-development"), fixture.old["alpha"])

    def test_dirty_checkout_blocks_all_updates_before_any_clean_mismatch_changes(self):
        fixture = self.fixture
        fixture.set_pin("alpha")
        (fixture.checkout("beta") / "library.cpp").write_text("// user edit\n", encoding="utf-8")
        result = self.assert_rejected_unchanged("--check")
        self.assertEqual(self.statuses(result)["beta"]["status"], "dirty")
        self.assertIn("No libraries were updated", self.assert_rejected_unchanged("--init").stderr)
        self.assertEqual(fixture.git(fixture.checkout("alpha"), "rev-parse", "HEAD"), fixture.old["alpha"])

    def test_staged_and_untracked_library_edits_are_preserved(self):
        fixture = self.fixture
        checkout = fixture.checkout("beta")
        (checkout / "library.cpp").write_text("// staged edit\n", encoding="utf-8")
        fixture.git(checkout, "add", "library.cpp")
        (checkout / "user-notes.txt").write_text("preserve user file\n", encoding="utf-8")
        self.assert_rejected_unchanged("--init")

    def test_unrelated_parent_edits_do_not_block_clean_library_initialization(self):
        fixture = self.fixture
        fixture.set_pin("alpha")
        (fixture.project / "application.txt").write_text("keep parent edits\n", encoding="utf-8")
        before_index = (fixture.project / ".git/index").read_bytes()
        self.assert_success(fixture.run("--init"))
        self.assertEqual((fixture.project / "application.txt").read_text(), "keep parent edits\n")
        self.assertEqual((fixture.project / ".git/index").read_bytes(), before_index)

    def test_ignored_file_collision_blocks_updates_without_overwriting_user_data(self):
        fixture = self.fixture
        fixture.set_pin("alpha")
        (fixture.checkout("alpha") / "future.txt").write_text("user-owned ignored data\n", encoding="utf-8")
        result = self.assert_rejected_unchanged("--init")
        self.assertIn("Ignored local files would be overwritten", result.stderr)

    def test_foreign_origin_is_reported_and_never_updated(self):
        fixture = self.fixture
        fixture.git(fixture.checkout("beta"), "remote", "set-url", "origin", "https://example.invalid/foreign.git")
        result = self.assert_rejected_unchanged("--check")
        self.assertEqual(self.statuses(result)["beta"]["status"], "invalid")
        self.assert_rejected_unchanged("--init")

    def test_local_submodule_url_override_is_preserved_and_rejected(self):
        fixture = self.fixture
        fixture.git(fixture.project, "config", "submodule.library-alpha.url", "https://example.invalid/foreign.git")
        self.assert_rejected_unchanged("--init")

    def test_global_url_override_for_missing_checkout_is_never_used(self):
        fixture = self.fixture
        relative = fixture.checkout("alpha").relative_to(fixture.project).as_posix()
        fixture.git(fixture.project, "submodule", "deinit", "--", relative)
        fixture.git(fixture.root, "config", "--global", "submodule.library-alpha.url", "https://example.invalid/foreign.git")
        result = self.assert_rejected_unchanged("--init")
        self.assertIn("No libraries were updated", result.stderr)

    def test_nonempty_uninitialized_path_is_never_replaced(self):
        fixture = self.fixture
        relative = fixture.checkout("alpha").relative_to(fixture.project).as_posix()
        fixture.git(fixture.project, "submodule", "deinit", "--", relative)
        (fixture.checkout("alpha") / "local-source.cpp").write_text("// preserve local source\n", encoding="utf-8")
        self.assert_rejected_unchanged("--init")

    def test_unregistered_manifest_path_is_reported_and_never_initialized(self):
        fixture = self.fixture
        libraries = [*fixture.libraries, {"id": "missing", "repo": "ESP-OS-Missing", "path": "ESPOS/components/missing"}]
        fixture.write_manifest(libraries)
        result = self.assert_rejected_unchanged("--check")
        self.assertEqual(self.statuses(result)["missing"]["status"], "unregistered")
        self.assert_rejected_unchanged("--init")

    def test_manifest_traversal_and_overlapping_aggregate_paths_are_rejected(self):
        fixture = self.fixture
        for path in ("../outside", "ESPOS/components/Drivers", "/absolute", "ESPOS/.git/objects"):
            with self.subTest(path=path):
                fixture.write_manifest([*fixture.libraries, {"id": "unsafe", "repo": "ESP-OS-Unsafe", "path": path}])
                self.assert_rejected_unchanged("--init")


if __name__ == "__main__":
    unittest.main()

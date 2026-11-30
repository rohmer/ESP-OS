#!/usr/bin/env python3
"""Inspect or initialize ESP-OS library submodules at the parent index's pins."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys


HERE = Path(__file__).resolve().parent
NAME = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]*\Z")


def git(root: Path, *arguments: str, optional: bool = False) -> str:
    # Status must not refresh a user's index. Public dependency cloning needs
    # no token, and an unattended initializer must never wait for credentials.
    result = subprocess.run(
        ["git", "-C", str(root), *arguments], capture_output=True,
        text=True, encoding="utf-8", errors="replace",
        env={**os.environ, "GIT_OPTIONAL_LOCKS": "0", "GIT_TERMINAL_PROMPT": "0"})
    if result.returncode:
        if optional and result.returncode == 1:
            return ""
        raise ValueError(result.stderr.strip() or "Git operation failed")
    return result.stdout.rstrip("\n")


def load_manifest(path: Path) -> tuple[str, list[dict]]:
    manifest = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(manifest, dict) or type(manifest.get("version")) is not int or manifest["version"] != 1:
        raise ValueError("Unsupported library manifest version")
    owner = manifest.get("owner", "")
    if not isinstance(owner, str) or not NAME.fullmatch(owner):
        raise ValueError("Invalid library repository owner")
    if manifest.get("path_base") != "workspace_root":
        raise ValueError("Library manifest paths must be relative to workspace_root")
    libraries = manifest.get("libraries")
    if not isinstance(libraries, list) or not libraries:
        raise ValueError("Library manifest has no libraries")
    ids, paths = set(), set()
    for library in libraries:
        if not isinstance(library, dict):
            raise ValueError("Invalid library manifest entry")
        for field in ("id", "repo"):
            value = library.get(field, "")
            if not isinstance(value, str) or not NAME.fullmatch(value):
                raise ValueError("Invalid library " + field)
        value = library.get("path", "")
        if not isinstance(value, str) or not value or "\\" in value:
            raise ValueError("Library paths must use relative POSIX spelling")
        path = PurePosixPath(value)
        if path.is_absolute() or path.as_posix() != value or any(
                not NAME.fullmatch(part) or part in (".", "..") or part.casefold() == ".git" for part in path.parts):
            raise ValueError("Library path escapes or redirects the workspace: " + value)
        if library["id"] in ids or value in paths:
            raise ValueError("Duplicate library id or path")
        if any(path in PurePosixPath(other).parents or PurePosixPath(other) in path.parents for other in paths):
            raise ValueError("Library submodules must have separate, non-overlapping paths")
        ids.add(library["id"])
        paths.add(value)
    return owner, libraries


def config_values(root: Path, *source: str) -> dict[str, str]:
    raw = git(root, "config", *source, "--null", "--get-regexp", r"^submodule\..*\.(path|url)$", optional=True)
    return dict(item.split("\n", 1) for item in raw.split("\0") if item)


def same_url(actual: str, expected: str) -> bool:
    return actual.removesuffix("/").removesuffix(".git") == expected.removesuffix(".git")


def inspect(root: Path, owner: str, libraries: list[dict]) -> list[dict]:
    paths = [library["path"] for library in libraries]
    entries: dict[str, list[tuple[str, str, str]]] = {}
    for item in git(root, "ls-files", "--stage", "-z", "--", *paths).split("\0"):
        if item:
            header, path = item.split("\t", 1)
            if path in paths:
                mode, revision, stage = header.split()
                entries.setdefault(path, []).append((mode, revision, stage))
    modules = config_values(root, "--file", str(root / ".gitmodules")) if (root / ".gitmodules").is_file() else {}
    configured_urls = config_values(root)
    result = []
    for library in libraries:
        relative = library["path"]
        checkout = root / relative
        entry = {"id": library["id"], "path": relative, "status": "unregistered", "expected": None, "actual": None}
        result.append(entry)
        indexed = entries.get(relative, [])
        if len(indexed) != 1 or indexed[0][0] != "160000" or indexed[0][2] != "0":
            entry["detail"] = "Path is not a resolved gitlink in the parent index"
            continue
        entry["expected"] = indexed[0][1]
        sections = [key[:-5] for key, value in modules.items() if key.endswith(".path") and value == relative]
        expected_url = f'https://github.com/{owner}/{library["repo"]}.git'
        if len(sections) != 1 or not same_url(modules.get(sections[0] + ".url", ""), expected_url):
            entry.update(status="invalid", detail=".gitmodules does not register the manifest repository at this path")
            continue
        configured = configured_urls.get(sections[0] + ".url")
        if configured and not same_url(configured, expected_url):
            entry.update(status="invalid", detail="Local submodule URL differs from the manifest; configuration was preserved")
            continue
        # Check ancestors as well as the leaf: Windows junctions can redirect a
        # driver directory despite an otherwise valid relative manifest path.
        if checkout.resolve() != checkout.absolute() or not checkout.resolve().is_relative_to(root):
            entry.update(status="invalid", detail="Checkout path redirects outside its expected location")
            continue
        if not (checkout / ".git").exists():
            if checkout.exists() and (not checkout.is_dir() or any(checkout.iterdir())):
                entry.update(status="invalid", detail="Uninitialized checkout contains local files; they were preserved")
            else:
                entry.update(status="missing", detail="Pinned submodule has not been initialized")
            continue
        try:
            if Path(git(checkout, "rev-parse", "--show-toplevel")).resolve() != checkout.resolve():
                raise ValueError("Checkout resolves to an ancestor repository")
            entry["actual"] = git(checkout, "rev-parse", "HEAD")
            origin = git(checkout, "config", "--get", "remote.origin.url", optional=True)
            if not same_url(origin, expected_url):
                raise ValueError("Checkout origin differs from the manifest repository")
            changes = git(checkout, "status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignore-submodules=none")
            if changes:
                entry.update(status="dirty", detail="Checkout has local changes; commit or move them before --init")
            elif entry["actual"] != entry["expected"]:
                entry.update(status="mismatched", detail="Clean checkout differs from the parent gitlink pin")
            else:
                entry.update(status="clean")
        except ValueError as error:
            entry.update(status="invalid", detail=str(error))
    return result


def initialize(root: Path, owner: str, libraries: list[dict], state: list[dict]) -> list[dict]:
    blocked = [entry for entry in state if entry["status"] not in ("clean", "missing", "mismatched")]
    if blocked:
        paths = ", ".join(entry["path"] + " (" + entry["status"] + ")" for entry in blocked)
        raise ValueError("No libraries were updated. Resolve these checkouts first: " + paths)
    # Refuse ignored user files that a different pin could overwrite. Fetching
    # is delegated to Git; when that commit is unavailable locally, conservatively
    # leave a checkout containing ignored files in place until it can be checked.
    for entry in state:
        if entry["status"] != "mismatched":
            continue
        checkout = root / entry["path"]
        ignored = git(checkout, "ls-files", "--others", "--ignored", "--exclude-standard", "-z")
        if not ignored:
            continue
        try:
            tracked = set(git(checkout, "ls-tree", "-r", "--name-only", "-z", entry["expected"]).split("\0"))
        except ValueError:
            raise ValueError("No libraries were updated. Preserve ignored files in " + entry["path"] +
                             " and make its pinned commit available locally before retrying --init") from None
        tracked_parents = {parent.as_posix() for name in tracked if name for parent in PurePosixPath(name).parents}
        if any(name in tracked or name in tracked_parents or any(parent.as_posix() in tracked for parent in PurePosixPath(name).parents)
               for name in ignored.split("\0") if name):
            raise ValueError("No libraries were updated. Ignored local files would be overwritten in " + entry["path"])
    # Recheck all worktrees immediately before invoking Git. No force, reset,
    # branch advancement or remote-tracking update is ever requested.
    current = inspect(root, owner, libraries)
    if current != state:
        raise ValueError("Library state changed during initialization; no libraries were updated")
    git(root, "submodule", "update", "--init", "--recursive", "--checkout", "--", *(library["path"] for library in libraries))
    return inspect(root, owner, libraries)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, help="ESP-OS checkout or a directory within it (default: this script's checkout)")
    parser.add_argument("--manifest", type=Path, default=HERE / "libraries.json")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="verify every manifest library is clean and at its gitlink pin")
    mode.add_argument("--init", action="store_true", help="initialize or update clean library submodules to the parent pins")
    args = parser.parse_args(argv)
    owner, libraries = load_manifest(args.manifest)
    start = (args.root or HERE).resolve()
    root = Path(git(start, "rev-parse", "--show-toplevel")).resolve()
    state = inspect(root, owner, libraries)
    if args.init:
        state = initialize(root, owner, libraries, state)
    ready = all(entry["status"] == "clean" for entry in state)
    print(json.dumps({"workspace_root": str(root), "status": "ready" if ready else "attention", "libraries": state}, indent=2))
    return int((args.check or args.init) and not ready)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(1)

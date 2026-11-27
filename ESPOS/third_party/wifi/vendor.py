#!/usr/bin/env python3
"""Verify or copy ESPOS's pinned Wi-Fi baseline from a local ESP-IDF checkout."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import subprocess


ROOT = Path(__file__).resolve().parent
MANIFEST = ROOT / "UPSTREAM.json"
REPOSITORY = "espressif/esp-idf"
TAG = "v6.1"
COMMIT = "fff9895c82d744c7237be8847347bdd1b07c6643"
LICENSE_BLOB = "d645695673349e3947e8e5ae42332d0ac3164cd7"
COMPONENT_TREES = {
    "esp_wifi": "35b3f994959b2da0cce297b3349dbc5350b1d21e",
    "wpa_supplicant": "3027171c131300a28acfa51adcef4714bc5b1ac7",
    "lwip": "6e4e2c6b725dfdf01e371d8562d4ed4fc21eff24",
    "esp_netif": "8e4d9b74f6f3c1c8ca23243096d85c03c67329dc",
    "esp_netif_stack": "f91fc6dfeb1975d60cee4ec54952bfffe8bff34c",
    "esp_event": "a3637c4936b64473783b0331465cec7c07756ecb",
    "esp_http_server": "b3c59474ed390757c716f867890fbc74e753367f",
    "nvs_flash": "dc7774818710f191b92d428b4e4351ec681c040a",
    "esp_phy": "d211d3204a5751557cfe3f3310a34ecf8e5e09a5",
    "esp_coex": "ae569746290ac059bee3eba5955d20626cba20cb",
}
SUBMODULES = {
    "components/esp_wifi/lib": ("espressif/esp32-wifi-lib", "7cd4d7b2b4acc38aead43b029ac9409c3eba9c54"),
    "components/lwip/lwip": ("espressif/esp-lwip", "c6f2f878e7b0f86033214b85547d579be43351e3"),
    "components/esp_phy/lib": ("espressif/esp-phy-lib", "5695f4f38108658bc4a33e4712c1ebcb34911434"),
    "components/esp_coex/lib": ("espressif/esp-coex-lib", "ddc56fa524a38df3098d2f36475fbe3eefe9b4f4"),
}
OMITTED = frozenset((".git", "test", "tests", "test_apps"))


def git(directory, *args, input_bytes=None):
    result = subprocess.run(
        ["git", "-C", str(directory), *args], input=input_bytes,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode:
        raise ValueError(f"Git command failed in {directory}: {result.stderr.decode('utf-8', errors='replace').strip()}")
    return result.stdout


def contained(name):
    relative = PurePosixPath(name)
    if relative.is_absolute() or not relative.parts or ".." in relative.parts or "\\" in name or ":" in name:
        raise ValueError(f"Unsafe vendored path: {name!r}")
    path = ROOT.joinpath(*relative.parts)
    if not path.resolve().is_relative_to(ROOT):
        raise ValueError(f"Vendored path escapes source directory: {name!r}")
    return path


def hashes(payload):
    return {
        "bytes": len(payload),
        "sha256": hashlib.sha256(payload).hexdigest(),
        "gitBlobSha1": hashlib.sha1(f"blob {len(payload)}\0".encode("ascii") + payload).hexdigest(),
    }


def verify():
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    if (manifest.get("format") != 1 or manifest.get("repository") != REPOSITORY
            or manifest.get("tag") != TAG or manifest.get("commit") != COMMIT
            or manifest.get("componentTrees") != COMPONENT_TREES):
        raise ValueError("Wi-Fi source manifest does not match the pinned source version")
    expected_submodules = {name: {"repository": repo, "commit": commit}
                           for name, (repo, commit) in SUBMODULES.items()}
    actual_submodules = {name: {"repository": entry.get("repository"), "commit": entry.get("commit")}
                         for name, entry in manifest.get("submodules", {}).items()}
    if actual_submodules != expected_submodules:
        raise ValueError("Wi-Fi source manifest has different nested repository pins")
    files = manifest["files"]
    names = set()
    for entry in files:
        name = entry["path"]
        if name in names:
            raise ValueError(f"Duplicate manifest path: {name}")
        names.add(name)
        path = contained(name)
        if path.is_symlink():
            raise ValueError(f"Vendored file is a symbolic link: {name}")
        payload = path.read_bytes()
        if any(hashes(payload)[key] != entry[key] for key in ("bytes", "sha256", "gitBlobSha1")):
            raise ValueError(f"Vendored Wi-Fi source changed: {name}")
    actual = {path.relative_to(ROOT).as_posix() for path in (ROOT / "components").rglob("*") if path.is_file()}
    expected = {name for name in names if name.startswith("components/")}
    if actual != expected:
        raise ValueError(f"Wi-Fi component inventory changed (extra: {sorted(actual - expected)[:5]}, missing: {sorted(expected - actual)[:5]})")
    return {"status": "verified", "tag": TAG, "commit": COMMIT,
            "components": len(COMPONENT_TREES), "files": len(files),
            "bytes": sum(entry["bytes"] for entry in files)}


def require_clean(directory, commit, paths=None):
    if git(directory, "rev-parse", "HEAD").decode("ascii").strip() != commit:
        raise ValueError(f"Checkout is not at pinned commit {commit}: {directory}")
    args = ["status", "--porcelain", "--untracked-files=normal"]
    if paths:
        args.extend(["--", *paths])
    if git(directory, *args).strip():
        raise ValueError(f"Refusing to copy a changed or uninitialized SDK checkout: {directory}")


def tree_entries(directory, tree):
    for record in git(directory, "ls-tree", "-rz", tree).split(b"\0"):
        if not record:
            continue
        metadata, name_bytes = record.split(b"\t", 1)
        mode, kind, object_id = metadata.decode("ascii").split()
        name = name_bytes.decode("utf-8")
        if any(part in OMITTED for part in PurePosixPath(name).parts):
            continue
        yield mode, kind, object_id, name


def read_blobs(directory, entries):
    # Read Git objects directly, avoiding checkout CRLF transformations. All bytes
    # and destinations are checked before any source file is published.
    object_ids = list(dict.fromkeys(entry["gitBlobSha1"] for entry in entries))
    output = git(directory, "cat-file", "--batch", input_bytes="".join(f"{sha}\n" for sha in object_ids).encode("ascii"))
    offset = 0
    payloads = {}
    for expected_sha in object_ids:
        end = output.index(b"\n", offset)
        sha, kind, size_text = output[offset:end].decode("ascii").split()
        size = int(size_text)
        payload = output[end + 1:end + 1 + size]
        offset = end + size + 2
        if sha != expected_sha or kind != "blob" or hashes(payload)["gitBlobSha1"] != sha:
            raise ValueError(f"SDK Git object did not match its pinned blob: {expected_sha}")
        payloads[sha] = payload
    if offset != len(output):
        raise ValueError("Unexpected trailing data from Git object reader")
    return payloads


def copy_from_sdk(sdk):
    sdk = sdk.resolve()
    if MANIFEST.exists():
        verify()  # Never erase local edits, even when replacing from the same SDK.
    require_clean(sdk, COMMIT, ["LICENSE", *(f"components/{name}" for name in COMPONENT_TREES)])
    if git(sdk, "rev-parse", f"refs/tags/{TAG}^{{commit}}").decode("ascii").strip() != COMMIT:
        raise ValueError(f"SDK tag {TAG} does not resolve to the pinned commit")
    entries_by_repo = {sdk: []}
    submodules = {}

    def add_entries(directory, tree, destination_prefix, upstream_prefix, repository, commit):
        for mode, kind, object_id, name in tree_entries(directory, tree):
            upstream_path = f"{upstream_prefix}/{name}" if upstream_prefix else name
            destination = f"{destination_prefix}/{name}"
            contained(destination)
            if kind == "commit":
                if upstream_path not in SUBMODULES:
                    raise ValueError(f"Unexpected SDK submodule: {upstream_path}")
                child_repo, child_commit = SUBMODULES[upstream_path]
                if object_id != child_commit:
                    raise ValueError(f"SDK submodule pin differs: {upstream_path}")
                child_dir = sdk.joinpath(*PurePosixPath(upstream_path).parts)
                require_clean(child_dir, child_commit)
                child_tree = git(child_dir, "rev-parse", f"{child_commit}^{{tree}}").decode("ascii").strip()
                submodules[upstream_path] = {"repository": child_repo,
                    "repositoryUrl": f"https://github.com/{child_repo}",
                    "commit": child_commit, "tree": child_tree}
                entries_by_repo[child_dir] = []
                add_entries(child_dir, child_tree, destination, "", child_repo, child_commit)
            elif kind == "blob" and mode in ("100644", "100755"):
                entries_by_repo[directory].append({"path": destination,
                    "repository": repository, "commit": commit,
                    "upstreamPath": upstream_path, "mode": mode,
                    "gitBlobSha1": object_id})
            else:
                raise ValueError(f"Unsupported source-tree entry: {upstream_path} ({mode} {kind})")

    for name, tree in COMPONENT_TREES.items():
        source_path = f"components/{name}"
        if git(sdk, "rev-parse", f"{COMMIT}:{source_path}").decode("ascii").strip() != tree:
            raise ValueError(f"SDK component tree differs: {source_path}")
        add_entries(sdk, tree, source_path, source_path, REPOSITORY, COMMIT)
    if set(submodules) != set(SUBMODULES):
        raise ValueError("SDK is missing one or more pinned nested repositories")
    entries_by_repo[sdk].append({"path": "LICENSE.IDF-APACHE-2.0.txt",
        "repository": REPOSITORY, "commit": COMMIT, "upstreamPath": "LICENSE",
        "mode": "100644", "gitBlobSha1": LICENSE_BLOB})
    results = []
    for directory, entries in entries_by_repo.items():
        payloads = read_blobs(directory, entries)
        for entry in entries:
            payload = payloads[entry["gitBlobSha1"]]
            target = contained(entry["path"])
            if target.exists() and (target.is_symlink() or target.read_bytes() != payload):
                raise ValueError(f"Refusing to overwrite different existing source: {entry['path']}")
            results.append((entry | hashes(payload), payload))
    expected = {entry["path"] for entry, _ in results}
    extra = [path.relative_to(ROOT).as_posix() for path in (ROOT / "components").rglob("*")
             if path.is_file() and path.relative_to(ROOT).as_posix() not in expected]
    if extra:
        raise ValueError(f"Refusing to replace a component tree with extra local files: {extra[:5]}")
    for entry, payload in results:
        target = contained(entry["path"])
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            target.write_bytes(payload)
    manifest = {"format": 1, "repository": REPOSITORY,
        "repositoryUrl": f"https://github.com/{REPOSITORY}", "tag": TAG, "commit": COMMIT,
        "componentTrees": COMPONENT_TREES, "submodules": submodules,
        "omittedPathNames": sorted(OMITTED), "localSourceChanges": [],
        "files": sorted((entry for entry, _ in results), key=lambda entry: entry["path"])}
    MANIFEST.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return verify()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--check", action="store_true", help="verify all local source hashes offline (default)")
    actions.add_argument("--from-sdk", type=Path, metavar="IDF_PATH", help="copy exact pinned Git objects from a clean SDK, including initialized submodules; never overwrite edits")
    args = parser.parse_args()
    try:
        print(json.dumps(copy_from_sdk(args.from_sdk) if args.from_sdk else verify(), indent=2))
        return 0
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"Wi-Fi vendor check failed: {error}\n")


if __name__ == "__main__":
    raise SystemExit(main())

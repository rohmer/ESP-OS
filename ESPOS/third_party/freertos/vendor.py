#!/usr/bin/env python3
"""Fetch or verify the pinned, unmodified ESP-IDF FreeRTOS component."""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path, PurePosixPath
import time
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


REPOSITORY = "espressif/esp-idf"
TAG = "v6.1"
COMMIT = "fff9895c82d744c7237be8847347bdd1b07c6643"
TREE = "ad6f1e7c5c5b4107543fec132a945a158506ae97"
LICENSE_BLOB = "d645695673349e3947e8e5ae42332d0ac3164cd7"
ROOT = Path(__file__).resolve().parent
MANIFEST = ROOT / "UPSTREAM.json"


def download(url):
    for attempt in range(3):
        try:
            request = Request(url, headers={"User-Agent": "ESPOS-FreeRTOS-vendor/1", "Accept": "application/vnd.github+json"})
            with urlopen(request, timeout=60) as response:
                return response.read()
        except (HTTPError, URLError, TimeoutError):
            if attempt == 2:
                raise
            time.sleep(attempt + 1)


def contained(name):
    relative = PurePosixPath(name)
    if relative.is_absolute() or not relative.parts or ".." in relative.parts or "\\" in name:
        raise ValueError(f"Unsafe vendored path: {name!r}")
    path = ROOT.joinpath(*relative.parts)
    if not path.resolve().is_relative_to(ROOT.resolve()):
        raise ValueError(f"Vendored path escapes source directory: {name!r}")
    return path


def sha256(payload):
    return hashlib.sha256(payload).hexdigest()


def verify():
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    if manifest.get("repository") != REPOSITORY or manifest.get("commit") != COMMIT or manifest.get("componentTree") != TREE:
        raise ValueError("FreeRTOS source manifest does not match the pinned source version")
    files = manifest["files"]
    for entry in files:
        path = contained(entry["path"])
        payload = path.read_bytes()
        if len(payload) != entry["bytes"] or sha256(payload) != entry["sha256"]:
            raise ValueError(f"Vendored FreeRTOS source changed: {entry['path']}")
    return {"status": "verified", "tag": TAG, "commit": COMMIT,
            "files": len(files), "bytes": sum(entry["bytes"] for entry in files)}


def fetch():
    # An update must never discard local source edits.
    if MANIFEST.exists():
        verify()
    tree = json.loads(download(f"https://api.github.com/repos/{REPOSITORY}/git/trees/{TREE}?recursive=1"))
    if tree.get("sha") != TREE or tree.get("truncated"):
        raise ValueError("GitHub did not return the complete pinned FreeRTOS source tree")
    entries = []
    for entry in tree["tree"]:
        name = entry["path"]
        if name == "test_apps" or name.startswith("test_apps/") or entry["type"] == "tree":
            continue
        if entry["type"] != "blob" or entry["mode"] not in ("100644", "100755"):
            raise ValueError(f"Unsupported source-tree entry: {name}")
        contained(name)
        entries.append({"path": name, "upstreamPath": f"components/freertos/{name}", "gitBlobSha1": entry["sha"]})
    entries.append({"path": "LICENSE.IDF-APACHE-2.0.txt", "upstreamPath": "LICENSE", "gitBlobSha1": LICENSE_BLOB})

    def get_file(entry):
        url = f"https://raw.githubusercontent.com/{REPOSITORY}/{COMMIT}/{entry['upstreamPath']}"
        payload = download(url)
        blob = hashlib.sha1(f"blob {len(payload)}\0".encode("ascii") + payload).hexdigest()
        if blob != entry["gitBlobSha1"]:
            raise ValueError(f"Downloaded file does not match its pinned Git blob: {entry['path']}")
        return entry | {"sha256": sha256(payload), "bytes": len(payload)}, payload

    # Fetch and validate everything before publishing source files.
    with ThreadPoolExecutor(max_workers=8) as executor:
        results = list(executor.map(get_file, entries))
    for entry, payload in results:
        target = contained(entry["path"])
        if target.exists() and target.read_bytes() != payload:
            raise ValueError(f"Refusing to replace different existing source: {entry['path']}")
    for entry, payload in results:
        target = contained(entry["path"])
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(payload)
    manifest = {
        "format": 1,
        "repository": REPOSITORY,
        "repositoryUrl": f"https://github.com/{REPOSITORY}",
        "tag": TAG,
        "commit": COMMIT,
        "componentTree": TREE,
        "sourcePath": "components/freertos",
        "defaultKernel": "FreeRTOS-Kernel (10.5.1, ESP-IDF modified)",
        "optionalKernel": "FreeRTOS-Kernel-SMP (11.1.0, ESP-IDF ports)",
        "omittedPaths": ["test_apps/"],
        "localSourceChanges": [],
        "files": sorted((entry for entry, _ in results), key=lambda entry: entry["path"]),
    }
    MANIFEST.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return verify()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fetch", action="store_true", help="download the pinned component from official GitHub HTTPS URLs")
    parser.add_argument("--check", action="store_true", help="verify local sources without network access (default)")
    args = parser.parse_args()
    if args.fetch and args.check:
        parser.error("choose --fetch or --check")
    try:
        print(json.dumps(fetch() if args.fetch else verify(), indent=2))
        return 0
    except (OSError, ValueError, KeyError, HTTPError, URLError) as error:
        parser.exit(1, f"FreeRTOS vendor check failed: {error}\n")


if __name__ == "__main__":
    raise SystemExit(main())

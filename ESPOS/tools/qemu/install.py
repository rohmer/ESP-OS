#!/usr/bin/env python3
"""Install a checksum-pinned Espressif QEMU host package inside ESPOS."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

from run import host_folder, inside


def main(argv=None):
    root = Path(__file__).resolve().parent
    metadata = json.loads((root / "UPSTREAM.json").read_text(encoding="utf-8"))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", choices=metadata["hosts"], default=host_folder())
    parser.add_argument("--archive", type=Path, help="Use a previously downloaded official archive")
    parser.add_argument("--verify", action="store_true", help="Check the installed executable version without downloading")
    args = parser.parse_args(argv)
    destination = root / args.host
    executable = destination / "qemu/bin" / ("qemu-system-xtensa.exe" if args.host.startswith("windows-") else "qemu-system-xtensa")
    if args.verify:
        if args.host != host_folder():
            raise ValueError("Verify must use this host's runtime")
        result = subprocess.run([str(executable), "--version"], check=True, capture_output=True, text=True)
        if metadata["version"] not in result.stdout:
            raise ValueError("Installed executable version differs from UPSTREAM.json")
        print(result.stdout, end="")
        return 0
    if destination.exists():
        raise ValueError("Runtime directory already exists; use --verify, or move it aside before reinstalling: " + str(destination))
    package = metadata["hosts"][args.host]
    with tempfile.TemporaryDirectory(prefix=".qemu-install-", dir=root) as location:
        stage = Path(location)
        archive = args.archive.resolve() if args.archive else stage / "package.tar.xz"
        if not args.archive:
            print("Downloading " + package["url"], flush=True)
            with urllib.request.urlopen(package["url"], timeout=90) as response, archive.open("wb") as output:
                shutil.copyfileobj(response, output)
        digest = hashlib.sha256()
        with archive.open("rb") as source:
            for data in iter(lambda: source.read(1024 * 1024), b""):
                digest.update(data)
        if archive.stat().st_size != package["size"] or digest.hexdigest() != package["sha256"]:
            raise ValueError("Downloaded archive does not match the official size/SHA-256 pin")
        unpacked = stage / "unpacked"
        unpacked.mkdir()
        with tarfile.open(archive) as source:
            for item in source:
                output = unpacked / item.name
                if not inside(output.resolve(), unpacked) or not item.name.startswith("qemu/") and item.name != "qemu":
                    raise ValueError("Unsafe archive path: " + item.name)
                if item.isdir():
                    output.mkdir(parents=True, exist_ok=True)
                elif item.isfile():
                    output.parent.mkdir(parents=True, exist_ok=True)
                    with source.extractfile(item) as content, output.open("xb") as target:
                        shutil.copyfileobj(content, target)
                    output.chmod(item.mode & 0o777)
                else:
                    raise ValueError("Unsupported archive link or special file: " + item.name)
        # The target did not exist when checked; rename refuses to merge files.
        unpacked.rename(destination)
    print("Installed " + str(destination))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print("QEMU installer: " + str(error), file=sys.stderr)
        raise SystemExit(1)

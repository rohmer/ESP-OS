#!/usr/bin/env python3
"""Check retained upstream bytes without downloading or overwriting anything."""
import argparse
import hashlib
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Read-only verification (the default)")
    parser.parse_args()
    root = Path(__file__).resolve().parent
    manifest = json.loads((root / "UPSTREAM.json").read_text(encoding="utf-8"))
    present = {source["component"] for source in manifest["sources"]
               if (root / "components" / source["component"]).is_dir()}
    differences = []
    checked = 0
    for record in manifest["files"]:
        path = Path(record["path"])
        if len(path.parts) < 3 or path.parts[0] != "components" or path.parts[1] not in present:
            continue
        target = root / path
        if not target.resolve().is_relative_to(root):
            raise ValueError("Upstream path redirects outside the source package")
        checked += 1
        if not target.is_file() or hashlib.sha256(target.read_bytes()).hexdigest() != record["sha256"]:
            differences.append(record["path"])
    print(json.dumps({"components": sorted(present), "checked_files": checked,
                      "status": "modified" if differences else "unchanged", "differences": differences}, indent=2))
    return 1 if differences else 0


if __name__ == "__main__":
    raise SystemExit(main())

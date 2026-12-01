"""Collect verified installable release files; keep evidence outside the package."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile
import zipfile


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def validate_installer(path: Path, version: str) -> None:
    if not path.is_file() or path.is_symlink():
        raise ValueError(f"Choose a regular installer file: {path}")
    if not re.search(r"(?<![0-9.])" + re.escape(version) + r"(?![0-9.])", path.name):
        raise ValueError(f"Installer filename must identify release {version}: {path.name}")
    with path.open("rb") as stream:
        header = stream.read(1024 * 1024)
    extension = path.suffix.lower()
    if extension == ".exe":
        if not path.name.lower().endswith("-setup.exe") or not header.startswith(b"MZ") or b"\xef\xbe\xad\xdeNullsoftInst" not in header:
            raise ValueError(f"Expected an actual NSIS setup executable: {path.name}")
    elif extension == ".vsix":
        with zipfile.ZipFile(path) as archive:
            required = {"[Content_Types].xml", "extension.vsixmanifest", "extension/package.json"}
            if not required.issubset(archive.namelist()):
                raise ValueError("VSIX is missing its installation manifests")
            metadata = json.loads(archive.read("extension/package.json"))
            if metadata.get("esposRelease", metadata.get("version")) != version:
                raise ValueError("VSIX version does not match the requested release")
    elif extension == ".deb":
        if not header.startswith(b"!<arch>\n"):
            raise ValueError("Invalid Debian installer")
    elif extension == ".msi":
        if not header.startswith(bytes.fromhex("d0cf11e0a1b11ae1")):
            raise ValueError("Invalid MSI installer")
    elif extension == ".pkg":
        if not header.startswith(b"xar!"):
            raise ValueError("Expected a flat macOS PKG installer")
    elif extension == ".dmg":
        with path.open("rb") as stream:
            stream.seek(-512, os.SEEK_END)
            if stream.read(4) != b"koly":
                raise ValueError("Invalid macOS installer disk image")
    else:
        raise ValueError(f"Release packages accept installers only, not {path.name}")


def verify_automatic_workbench(source: Path, parent: dict, workbench: dict, version: str) -> dict:
    """The producer binds the parent bytes to the exact automatically run child."""
    path = Path(str(source) + ".manifest.json")
    if not path.is_file() or path.is_symlink():
        raise ValueError(f"Missing automatic Workbench producer manifest: {path.name}")
    metadata = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(metadata, dict):
        raise ValueError("Invalid parent installer manifest")
    if metadata.get("developmentFixture") is True or metadata.get("sourceDirty") is True:
        raise ValueError("Development installer artifacts cannot be released")
    own, child = metadata.get("installer"), metadata.get("corpusWorkbench")
    if not isinstance(own, dict) or any(own.get(key) != parent[key] for key in ("file", "bytes", "sha256")):
        raise ValueError("Parent installer bytes differ from the producer manifest")
    if not isinstance(child, dict) or child.get("automaticInstall") is not True or child.get("version") != version:
        raise ValueError("Parent installer must install Corpus Workbench automatically")
    if any(child.get(key) != workbench[key] for key in ("file", "bytes", "sha256")):
        raise ValueError("Bundled Workbench differs from the standalone release installer")
    return metadata


def collect(version: str, installers: list[Path], output: Path, evidence: Path, archive: Path | None = None) -> dict:
    if not re.fullmatch(r"\d+\.\d+\.\d+(?:\.\d+)?", version):
        raise ValueError("Use a three- or four-part numeric release version")
    output, evidence = output.resolve(), evidence.resolve()
    if evidence == output or evidence.is_relative_to(output):
        raise ValueError("Release evidence must be outside the installer directory")
    if archive is not None:
        archive = archive.resolve()
        if archive == output or archive.is_relative_to(output) or archive.suffix != ".zip":
            raise ValueError("Put the optional ZIP package outside the installer directory")
        if archive.exists():
            raise FileExistsError(f"ZIP package already exists: {archive}")
    if not installers:
        raise ValueError("Select at least one installer")
    sources = [path.absolute() for path in installers]
    names = [path.name for path in sources]
    workbench = f"CorpusWorkbench-{version}-windows-x64-setup.exe"
    if workbench not in names:
        raise ValueError(f"Every release must include the Corpus Workbench installer: {workbench}")
    if len(set(name.casefold() for name in names)) != len(names):
        raise ValueError("Installer names must be unique")
    records = []
    for source in sources:
        validate_installer(source, version)
        if source.suffix.lower() == ".vsix":
            raise ValueError("Publish the ESP-OS setup with automatic Workbench installation; keep its raw VSIX inside that setup")
        records.append({"file": source.name, "bytes": source.stat().st_size, "sha256": digest(source)})
    workbench_record = next(record for record in records if record["file"] == workbench)
    producers = {}
    for source, record in zip(sources, records):
        if source.name.startswith(("ESP-OS-", "LVGL-UI-Creator-")) and source.name.endswith("-setup.exe"):
            producers[source.name] = verify_automatic_workbench(source, record, workbench_record, version)
    if output.exists():
        if not output.is_dir() or output.is_symlink():
            raise ValueError("Installer output must be a direct directory")
        for existing in output.iterdir():
            if existing.name not in names or not existing.is_file() or existing.is_symlink():
                raise ValueError(f"Output contains a non-release file; use a new directory: {existing.name}")
        for record in records:
            target = output / record["file"]
            if target.exists() and digest(target) != record["sha256"]:
                raise FileExistsError(f"Existing installer differs; use a new directory: {target}")
    output.mkdir(parents=True, exist_ok=True)
    for source, record in zip(sources, records):
        destination = output / record["file"]
        if not destination.exists():
            descriptor, temporary_name = tempfile.mkstemp(prefix=".installer-", dir=output)
            os.close(descriptor)
            temporary = Path(temporary_name)
            try:
                shutil.copyfile(source, temporary)
                if digest(temporary) != record["sha256"]:
                    raise ValueError("Installer changed during copying")
                temporary.replace(destination)
            finally:
                temporary.unlink(missing_ok=True)
    manifest = {"version": version, "packages": records, "installers_only": True,
                "automatic_workbench_installers": sorted(producers)}
    evidence.mkdir(parents=True, exist_ok=True)
    for name, producer in producers.items():
        (evidence / (name + ".manifest.json")).write_text(json.dumps(producer, indent=2) + "\n", encoding="utf-8")
    (evidence / "release.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    (evidence / "SHA256SUMS").write_text("".join(f"{item['sha256']}  {item['file']}\n" for item in records), encoding="ascii")
    if archive is not None:
        archive.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_STORED) as bundle:
            for record in records:
                bundle.write(output / record["file"], record["file"])
        with zipfile.ZipFile(archive) as bundle:
            if sorted(bundle.namelist()) != sorted(names):
                raise ValueError("Installer ZIP contains unexpected entries")
    return manifest


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--installer", type=Path, action="append", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--archive", type=Path)
    args = parser.parse_args()
    manifest = collect(args.version, args.installer, args.output, args.evidence, args.archive)
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()

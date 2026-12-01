"""Build the Windows x64 ESP-OS setup that installs VSIX and Workbench together."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import tempfile
import zipfile
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.hexdigest()


def regular(path: Path) -> Path:
    if path.is_symlink() or not path.is_file():
        raise ValueError("Expected a regular release input: " + str(path))
    return path.resolve(strict=True)


def version_number(value: str) -> str:
    if not re.fullmatch(r"\d+\.\d+\.\d+\.\d+", value) or any(int(part) > 65535 for part in value.split(".")):
        raise ValueError("Use four numeric version components between 0 and 65535")
    return value


def validate_vsix(path: Path, version: str) -> dict:
    path = regular(path)
    if path.name != f"esp-os-tools-{version}-win32-x64.vsix":
        raise ValueError("VSIX filename does not match the requested release")
    with zipfile.ZipFile(path) as archive:
        required = {"extension/package.json", "extension.vsixmanifest", "[Content_Types].xml", "extension/out/extension.js"}
        if not required.issubset(archive.namelist()):
            raise ValueError("Not a complete installable ESP-OS VSIX")
        metadata = json.loads(archive.read("extension/package.json"))
        if metadata.get("esposRelease") != version or metadata.get("publisher") != "rohmer" or metadata.get("name") != "esp-os-tools":
            raise ValueError("VSIX release/product metadata does not match")
        identity = ET.fromstring(archive.read("extension.vsixmanifest")).find("{*}Metadata/{*}Identity")
        expected_semver = ".".join(version.split(".")[:3]) + "+" + version.split(".")[3]
        if identity is None or identity.attrib.get("Publisher") != "rohmer" or identity.attrib.get("Id") != "esp-os-tools" or identity.attrib.get("Version") != expected_semver or identity.attrib.get("TargetPlatform") != "win32-x64" or metadata.get("version") != expected_semver:
            raise ValueError("VSIX installation identity/version/architecture does not match")
    return {"file": path.name, "version": version, "bytes": path.stat().st_size, "sha256": digest(path)}


def validate_workbench(path: Path, version: str) -> dict:
    path = regular(path)
    if path.name != f"CorpusWorkbench-{version}-windows-x64-setup.exe":
        raise ValueError("Workbench setup filename does not match the requested release")
    with path.open("rb") as stream:
        header = stream.read(1024 * 1024)
    if not header.startswith(b"MZ") or b"\xef\xbe\xad\xdeNullsoftInst" not in header:
        raise ValueError("Workbench input is not an actual NSIS installer")
    value = digest(path)
    recorded = Path(str(path) + ".sha256").read_text(encoding="utf-8-sig").split()
    if not recorded or recorded[0].lower() != value:
        raise ValueError("Workbench installer checksum does not match")
    producer = json.loads(Path(str(path) + ".manifest.json").read_text(encoding="utf-8-sig"))
    if producer.get("file") != path.name or producer.get("version") != version or producer.get("bytes") != path.stat().st_size or producer.get("sha256") != value:
        raise ValueError("Workbench producer metadata does not match the installer")
    return {"file": path.name, "version": version, "bytes": path.stat().st_size, "sha256": value, "automaticInstall": True}


def nsi_quote(value: str) -> str:
    if any(ord(char) < 32 for char in value):
        raise ValueError("Control character in installer path")
    return '"' + value.replace('$', '$$').replace('"', '$\\"') + '"'


def write_macros(payload: Path, records: list[dict], target: Path) -> None:
    lines = ["; Generated exact owned-file inventory", "!macro InstallOwnedFiles", "  SetCompress off"]
    directories = set()
    for item in records:
        name = item["path"]
        relative = PurePosixPath(name)
        if relative.is_absolute() or ".." in relative.parts or relative.as_posix() != name or any(c in name for c in '\\:"*?<>|'):
            raise ValueError("Unsafe payload path: " + name)
        parent = relative.parent.as_posix()
        suffix = "" if parent == "." else "\\" + parent.replace("/", "\\")
        lines += ['  SetOutPath "$INSTDIR' + suffix.replace('$', '$$') + '"', "  ClearErrors",
                  "  File " + nsi_quote("/oname=" + relative.name) + " " + nsi_quote(str(payload / name)), "  IfErrors install_files_failed"]
        for directory in relative.parents:
            if directory.as_posix() != ".": directories.add(directory.as_posix())
    lines += ["  SetCompress auto", "!macroend", "!macro UninstallOwnedFiles"]
    for item in records:
        lines.append('  ClearErrors')
        lines.append('  Delete "$INSTDIR\\' + item["path"].replace("/", "\\").replace('$', '$$') + '"')
        lines.append('  IfErrors uninstall_files_failed')
    for directory in sorted(directories, key=lambda name: (-name.count("/"), name), reverse=False):
        lines.append('  RMDir "$INSTDIR\\' + directory.replace("/", "\\").replace('$', '$$') + '"')
    lines += ["!macroend", ""]
    target.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def source_state() -> tuple[str, bool]:
    commit = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
    changed = subprocess.check_output(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=all", "--", str(HERE.relative_to(ROOT))], text=True)
    return commit, bool(changed.strip())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="0.9.6.2")
    parser.add_argument("--vsix", type=Path, required=True)
    parser.add_argument("--corpus-workbench-installer", type=Path, required=True)
    parser.add_argument("--nsis", type=Path, required=True)
    parser.add_argument("--build-root", type=Path)
    parser.add_argument("--development-fixture", action="store_true", help="Allow uncommitted packaging source; never publish this artifact")
    args = parser.parse_args()
    version = version_number(args.version)
    vsix, workbench = regular(args.vsix), regular(args.corpus_workbench_installer)
    vsix_info, workbench_info = validate_vsix(vsix, version), validate_workbench(workbench, version)
    compiler = regular(args.nsis)
    commit, dirty = source_state()
    if dirty and not args.development_fixture:
        raise ValueError("Commit the setup packaging source before a release build, or use --development-fixture for tests")
    work = (args.build_root or ROOT / "build/release-work" / version / "espos").resolve()
    work.mkdir(parents=True, exist_ok=True)
    payload = Path(tempfile.mkdtemp(prefix="payload-", dir=work))
    (payload / "packages").mkdir()
    for source, expected in ((vsix, vsix_info), (workbench, workbench_info)):
        staged = payload / "packages" / source.name
        shutil.copyfile(source, staged)
        if staged.stat().st_size != expected["bytes"] or digest(staged) != expected["sha256"]:
            raise ValueError("Release input changed during staging: " + source.name)
    shutil.copyfile(HERE / "INSTALLED_README.txt", payload / "README.txt")
    records = [{"path": p.relative_to(payload).as_posix(), "bytes": p.stat().st_size, "sha256": digest(p)}
               for p in sorted(payload.rglob("*")) if p.is_file()]
    inventory = {"format": 1, "product": "ESPOSTools", "version": version, "files": records,
                 "corpusWorkbench": workbench_info, "vsix": vsix_info, "sourceRevision": commit,
                 "sourceDirty": dirty, "developmentFixture": args.development_fixture}
    manifest = payload / "install-manifest.json"
    manifest.write_text(json.dumps(inventory, indent=2) + "\n", encoding="utf-8")
    records = [*records, {"path": manifest.name, "bytes": manifest.stat().st_size, "sha256": digest(manifest)}]
    include = work / "Files.nsh"
    write_macros(payload, records, include)
    packages = work / "packages"; packages.mkdir(exist_ok=True)
    installer = packages / f"ESP-OS-{version}-windows-x64-setup.exe"
    subprocess.run([str(compiler), "/V2", "/DRELEASE_VERSION=" + version, "/DOUTPUT_FILE=" + str(installer),
                    "/DFILES_INCLUDE=" + str(include), "/DWORKBENCH_FILE=" + workbench.name,
                    "/DVSIX_FILE=" + vsix.name, str(HERE / "Installer.nsi")], check=True)
    result = {"format": 1, "product": "ESPOSTools", "version": version, "runtimeIdentifier": "win-x64",
              "installer": {"file": installer.name, "bytes": installer.stat().st_size, "sha256": digest(installer)},
              "corpusWorkbench": workbench_info, "vsix": vsix_info, "payload": str(payload),
              "sourceRevision": commit, "sourceDirty": dirty, "developmentFixture": args.development_fixture}
    Path(str(installer) + ".manifest.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    Path(str(installer) + ".sha256").write_text(f"{result['installer']['sha256']}  {installer.name}\n", encoding="ascii")
    (work / "package-result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__": main()

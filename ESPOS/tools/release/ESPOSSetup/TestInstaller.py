"""Exercise the real ESP-OS setup in an isolated prefix, without reloading Code.

This runs the bundled, real Corpus Workbench installer and application, verifies
failure propagation with an explicit CLI fixture, then optionally installs the
VSIX with the real Code CLI in separate extension/user-data directories.
"""
from __future__ import annotations

import argparse
import configparser
import ctypes
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import uuid
from functools import cache

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.hexdigest()


def mode(path: Path) -> configparser.ConfigParser:
    document = configparser.ConfigParser()
    data = path.read_bytes()
    document.read_string(data.decode("utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"))
    return document


def invoke(command, environment, expected=0, timeout=480):
    result = subprocess.run(command, env=environment, capture_output=True, text=True,
                            encoding="utf-8", errors="replace", timeout=timeout,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode != expected:
        raise RuntimeError(f"Expected exit {expected}, got {result.returncode}: {result.stdout[-1500:]} {result.stderr[-1500:]}")
    return result


def known_folder(number):
    buffer = ctypes.create_unicode_buffer(32768)
    if ctypes.windll.shell32.SHGetFolderPathW(None, number, None, 0, buffer) != 0:
        raise OSError("Cannot resolve Windows known folder")
    return Path(buffer.value)


@cache
def workbench_test_module():
    spec = importlib.util.spec_from_file_location("workbench_installer_test", ROOT / "ESPOS/third_party/AdvancedKeyboard/tools/CorpusWorkbench/Packaging/TestInstaller.py")
    workbench_test = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(workbench_test)
    return workbench_test


def production_snapshot():
    # Load the independent snapshot helper once so concurrent source builds
    # cannot change the snapshot schema halfway through this long runtime test.
    snapshot = workbench_test_module().production_snapshot()
    import winreg
    keys = {}
    for name in (r"Software\ESP-OS\Setup", r"Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools"):
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, name, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as key:
                values = []
                for index in range(winreg.QueryInfoKey(key)[1]):
                    values.append(winreg.EnumValue(key, index))
                keys[name] = values
        except FileNotFoundError:
            keys[name] = None
    paths = [Path.home() / ".vscode/extensions/extensions.json", known_folder(0x1a) / "Code/User/settings.json"]
    shortcuts = known_folder(2) / "ESP-OS Tools"
    if shortcuts.exists(): paths.extend(path for path in shortcuts.rglob("*") if path.is_file())
    snapshot.update(wrapperRegistry=keys, wrapperShortcutDirectory=shortcuts.exists(),
                    codeAndWrapperFiles={str(path): digest(path) if path.is_file() else None for path in paths})
    return snapshot


def install_command(installer, prefix, code):
    # NSIS GetOptions accepts /NAME="value with spaces" rather than a quoted
    # whole /NAME=value token. /D has its own grammar and must remain last.
    return subprocess.list2cmdline([str(installer), "/S", "/ISOLATED"]) + ' /CODECLI="' + str(code) + '" /D=' + str(prefix)


def remove_wrapper(prefix, environment):
    invoke(subprocess.list2cmdline([str(prefix / "Uninstall.exe"), "/S"]) + " _?=" + str(prefix), environment)
    # _?= keeps the uninstaller synchronous and in place; remove only that file.
    uninstaller = prefix / "Uninstall.exe"
    if uninstaller.exists(): uninstaller.unlink()


def installed(prefix, release):
    marker = mode(prefix / "install-mode.ini")
    for key, value in {"Product": "ESPOSTools", "Version": release["version"], "Isolated": "1", "Complete": "1"}.items():
        if marker.get("Installer", key) != value:
            raise RuntimeError("Unexpected ESP-OS installer state: " + key)
    inventory = json.loads((prefix / "install-manifest.json").read_text(encoding="utf-8"))
    if inventory["corpusWorkbench"] != release["corpusWorkbench"] or inventory["corpusWorkbench"].get("automaticInstall") is not True:
        raise RuntimeError("Bundled Workbench differs from the published component contract")
    for record in inventory["files"]:
        path = prefix / record["path"]
        if path.stat().st_size != record["bytes"] or digest(path) != record["sha256"]:
            raise RuntimeError("Installed owned file differs: " + record["path"])
    child = prefix / "components/CorpusWorkbench"
    marker = mode(child / "install-mode.ini")
    if marker.get("Installer", "Product") != "CorpusWorkbench" or marker.get("Installer", "Version") != release["version"] or marker.get("Installer", "Isolated") != "1":
        raise RuntimeError("Parent did not install its matching isolated Workbench")
    child_inventory = json.loads((child / "install-manifest.json").read_text(encoding="utf-8"))
    for record in child_inventory["files"]:
        path = child / record["path"]
        if path.stat().st_size != record["bytes"] or digest(path) != record["sha256"]:
            raise RuntimeError("Parent installed an incomplete Workbench: " + record["path"])
    return child


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installer", type=Path, required=True)
    parser.add_argument("--code-cli", type=Path, help="Also exercise the actual installed VS Code CLI in isolated directories")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if os.name != "nt": parser.error("Actual NSIS tests require Windows")
    installer = args.installer.resolve(strict=True)
    release = json.loads(Path(str(installer) + ".manifest.json").read_text(encoding="utf-8"))
    if installer.stat().st_size != release["installer"]["bytes"] or digest(installer) != release["installer"]["sha256"]:
        parser.error("Setup differs from its producer manifest")
    output = (args.output or ROOT / "build" / ("espos-setup-test-" + uuid.uuid4().hex[:8])).resolve()
    if not output.is_relative_to(ROOT / "build") or output.exists():
        parser.error("Choose a new output directory under the repository's build directory")
    output.mkdir(parents=True)
    temporary = output / "tmp"; temporary.mkdir()
    environment = dict(os.environ, TEMP=str(temporary), TMP=str(temporary))
    before = production_snapshot()
    (output / "production-before.json").write_text(json.dumps(before, indent=2), encoding="utf-8")
    prefix = output / "ESP-OS setup & tools"
    fixture = output / "cli fixture"; fixture.mkdir()
    code = fixture / "code.cmd"
    log = fixture / "invocations.txt"
    def stub(exit_code):
        code.write_text(f'@echo off\n>> "{log}" echo %*\nexit /b {exit_code}\n', encoding="utf-8", newline="\r\n")
    stub(0)
    command = install_command(installer, prefix, code)
    invoke(install_command(installer, output / "missing-code", output / "does-not-exist.cmd"), environment, 10)
    if (output / "missing-code").exists(): raise RuntimeError("Missing-Code preflight changed the destination")
    invoke(subprocess.list2cmdline([str(installer), "/S", "/ISOLATED"]) + ' /CODECLI="' + str(code) + '"', environment, 2)
    invoke(subprocess.list2cmdline([str(installer), "/S", "/ISOLATED", "/CODECLI=" + str(code)]) + " /D=" + str(output / "bad-quoting"), environment, 10)
    if (output / "bad-quoting").exists(): raise RuntimeError("Invalid explicit-CLI quoting silently selected the normal CLI")
    invoke(command, environment)
    child = installed(prefix, release)
    arguments = log.read_text(encoding="utf-8")
    if not all(flag in arguments for flag in ("--install-extension", "--force", "--do-not-sync", "--extensions-dir", "--user-data-dir")):
        raise RuntimeError("Code invocation omitted the VSIX install or isolation arguments")
    smoke = output / "workbench-smoke.json"
    invoke([str(child / "CorpusWorkbench.exe"), "--smoke-test", str(smoke)], environment)
    if json.loads(smoke.read_text(encoding="utf-8-sig")).get("status") != "passed":
        raise RuntimeError("Parent-installed Workbench application failed its smoke test")
    sentinel = child / "keep-user-corpus.txt"; sentinel.write_bytes(b"User corpus must survive.\n")
    extension = prefix / "components/VSCode/extensions"; extension.mkdir(parents=True, exist_ok=True)
    user_extension = extension / "keep-user-extension.txt"; user_extension.write_bytes(b"Independent extension.\n")
    invoke(command, environment)
    installed(prefix, release)
    if sentinel.read_bytes() != b"User corpus must survive.\n": raise RuntimeError("Upgrade changed a user corpus")
    # A real child refusal must stop the parent before the Code CLI is called.
    child_marker = child / "install-mode.ini"
    saved = child_marker.read_bytes()
    config = mode(child_marker); config.set("Installer", "Product", "ForeignProduct")
    with child_marker.open("w", encoding="utf-16") as stream: config.write(stream)
    calls = log.read_bytes()
    try:
        invoke(command, environment, 30)
    finally:
        child_marker.write_bytes(saved)
    if log.read_bytes() != calls: raise RuntimeError("Code was invoked despite a failed Workbench installation")
    if mode(prefix / "install-mode.ini").get("Installer", "Complete") != "0": raise RuntimeError("Failed child was marked complete")
    # Code CLI refusal must be visible even after Workbench succeeded.
    stub(13)
    invoke(command, environment, 31)
    if mode(prefix / "install-mode.ini").get("Installer", "CodeExitCode") != "13": raise RuntimeError("Code failure was lost")
    stub(0)
    invoke(command, environment)
    installed(prefix, release)
    real_code_report = "not requested"
    if args.code_cli:
        invoke(install_command(installer, prefix, args.code_cli.resolve(strict=True)), environment, timeout=600)
        installed(prefix, release)
        cli_environment = dict(environment, VSCODE_CLI="1")
        query = subprocess.list2cmdline([os.environ["COMSPEC"], "/D", "/V:OFF", "/S", "/C"]) + ' ""' + str(args.code_cli.resolve()) + '" --list-extensions --show-versions --extensions-dir "' + str(extension) + '" --user-data-dir "' + str(prefix / "components/VSCode/user-data") + '""'
        result = invoke(query, cli_environment)
        if "rohmer.esp-os-tools@" not in result.stdout: raise RuntimeError("Real VS Code CLI did not install the bundled extension")
        real_code_report = result.stdout.strip()
    remove_wrapper(prefix, environment)
    if not (child / "CorpusWorkbench.exe").is_file() or not sentinel.is_file() or not user_extension.is_file():
        raise RuntimeError("Parent uninstall removed shared components or user files")
    for name in ("README.txt", "install-manifest.json", "install-mode.ini", "packages"):
        if (prefix / name).exists(): raise RuntimeError("Parent uninstall left its owned files: " + name)
    after = production_snapshot()
    (output / "production-after.json").write_text(json.dumps(after, indent=2), encoding="utf-8")
    if after != before: raise RuntimeError("Isolated tests changed real preferences, registry or installed extensions")
    report = {"status": "passed", "version": release["version"], "installerSha256": release["installer"]["sha256"],
              "corpusWorkbenchSha256": release["corpusWorkbench"]["sha256"], "actualCodeCLI": real_code_report,
              "checks": ["missing-code preflight", "isolated default rejected", "parent alone installs full Workbench", "Workbench UI smoke",
                         "upgrade", "child failure stops Code", "Code failure propagates", "shared components survive uninstall", "production state unchanged"]}
    (output / "result.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__": main()

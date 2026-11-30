#!/usr/bin/env python3
"""Build reviewable library repositories without changing the ESPOS checkout.

Only current files selected by the parent Git index (including untracked,
nonignored files) are exported. Run this before replacing directories with
submodules. No Git repository is initialized and nothing is published here.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
from urllib.parse import unquote


HERE = Path(__file__).resolve().parent
SKIP_DIRECTORIES = {".git", "__pycache__", ".pytest_cache", ".mypy_cache", ".ruff_cache",
                    "node_modules", ".venv", "venv", ".vs", ".pio", "CMakeFiles", "managed_components", ".creator"}
SKIP_FILENAMES = {".DS_Store", "Thumbs.db", "CMakeCache.txt", "cmake_install.cmake",
                  "compile_commands.json", "id_rsa", "id_ed25519", "credentials",
                  "credentials.json", "secrets.json", ".netrc", ".npmrc", ".pypirc",
                  "sdkconfig", "sdkconfig.old", "sdkconfig.p4", "sdkconfig.p4.old", "sdkconfig.stream", "sdkconfig.stream.old"}
BUILD_SUFFIXES = {".pyc", ".pyo", ".o", ".obj", ".a", ".so", ".dll", ".exe", ".pdb", ".ilk"}
PRIVATE_KEY = re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----")
MARKDOWN_LINK = re.compile(r"(?P<prefix>!?\[[^\]\n]*\]\()(?P<url><[^>\n]+>|[^\s)]+)(?P<suffix>[^)\n]*\))")
FULL_SHA = re.compile(r"^[0-9a-fA-F]{40}$")
PACKAGE_IGNORE = """# Local build products, SDK caches and generated settings
build/
build-*/
build_*/
cmake-build-*/
managed_components/
.creator/
.espos/
.cache/
.pio/
.vs/
__pycache__/
*.pyc
*.o
*.obj
*.a
*.so
*.lib
*.bin
*.elf
*.map
*.exe
*.dll
*.pdb
*.log
sdkconfig
sdkconfig.old
sdkconfig.p4
sdkconfig.p4.old
sdkconfig.stream
sdkconfig.stream.old
CMakeCache.txt
CMakeFiles/
CMakeUserPresets.json
compile_commands.json
espos_*_config.h
# Private local files; existing tracked upstream fixtures stay tracked.
.env
.env.*
!.env.example
!.env.sample
!.env.template
id_rsa
id_ed25519
credentials
credentials.json
secrets.json
*.pfx
*.p12
"""


def relative_path(value: str) -> Path:
    pure = PurePosixPath(value.replace("\\", "/"))
    if pure.is_absolute() or ".." in pure.parts or (pure.parts and ":" in pure.parts[0]):
        raise ValueError(f"Expected a repository-relative path: {value}")
    return Path(*pure.parts)


def is_exportable(path: Path) -> bool:
    """Exclude artifacts and common credential files, even when tracked."""
    for part in path.parts[:-1]:
        if part in SKIP_DIRECTORIES or re.match(r"^(?:build(?:[-_].*)?|cmake-build-.*)$", part, re.I):
            return False
    name = path.name
    if name in SKIP_FILENAMES or path.suffix.lower() in BUILD_SUFFIXES | {".p12", ".pfx"}:
        return False
    if (name == ".env" or name.startswith(".env.")) and not name.endswith((".example", ".sample", ".template")):
        return False
    return True


def git_snapshot_files(root: Path) -> list[Path]:
    """Take one parent-index snapshot before any library directory is moved."""
    result = subprocess.run(["git", "-C", str(root), "ls-files", "--cached", "--others",
                             "--exclude-standard", "-z"], check=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE)
    files = set()
    for raw in result.stdout.split(b"\0"):
        if not raw:
            continue
        rel = relative_path(os.fsdecode(raw))
        source = root / rel
        if not is_exportable(rel) or not source.is_file() or source.is_symlink():
            continue
        if source.suffix.lower() in {".key", ".pem"}:
            with source.open("rb") as stream:
                if PRIVATE_KEY.search(stream.read(8192)):
                    published_fixture = {"vendor", "upstream", "third_party", "tests", "fixtures"}.intersection(rel.parts)
                    if not published_fixture:
                        print(f"Review excluded potential private key: {rel.as_posix()}", file=sys.stderr)
                        continue
        files.add(rel)
    return sorted(files, key=lambda p: p.as_posix())


def verified_upstream_files(root: Path, manifest: dict) -> list[Path]:
    """Recover public pinned assets hidden by broad parent ignore patterns."""
    result = set()
    for library in manifest["libraries"]:
        library_path = relative_path(library["path"])
        for upstream in library.get("license", {}).get("third_party", []):
            default_base = library_path / relative_path(upstream["path"])
            for provenance in upstream.get("provenance_files", []):
                inventory = root / library_path / relative_path(provenance)
                if not inventory.is_file():
                    continue
                data = json.loads(inventory.read_text(encoding="utf-8-sig"))

                def walk(node, base):
                    if isinstance(node, list):
                        for child in node:
                            walk(child, base)
                        return
                    if not isinstance(node, dict):
                        return
                    if "directory" in node:
                        base = library_path / relative_path(node["directory"])
                    records = list(node.get("files_sha256", {}).items())
                    records += [(entry["path"], entry["sha256"]) for entry in node.get("files", [])
                                if isinstance(entry, dict) and "path" in entry and "sha256" in entry]
                    for name, digest in records:
                        rel = base / relative_path(name)
                        source = root / rel
                        if not source.is_file() or source.is_symlink():
                            raise ValueError(f"Pinned upstream file is missing: {rel.as_posix()}")
                        if hashlib.sha256(source.read_bytes()).hexdigest().lower() != digest.lower():
                            raise ValueError(f"Pinned upstream hash differs: {rel.as_posix()}")
                        result.add(rel)
                    for key, child in node.items():
                        if key not in {"files", "files_sha256"} and isinstance(child, (dict, list)):
                            walk(child, base)

                walk(data, default_base)
    return sorted(result, key=lambda p: p.as_posix())


def load_locks(path: Path | None) -> dict[str, str]:
    if path is None:
        return {}
    raw = json.loads(path.read_text(encoding="utf-8"))
    raw = raw.get("commits", raw)
    locks = {}
    for key, value in raw.items():
        commit = value.get("commit") if isinstance(value, dict) else value
        if not isinstance(commit, str) or not FULL_SHA.fullmatch(commit):
            raise ValueError(f"Dependency {key} requires a full 40-character Git commit")
        locks[key] = commit.lower()
    return locks


def _repo_url(owner: str, repo: str) -> str:
    if not re.fullmatch(r"[A-Za-z0-9_.-]+", owner) or not re.fullmatch(r"[A-Za-z0-9_.-]+", repo):
        raise ValueError("Repository owner and name must be plain GitHub names")
    return f"https://github.com/{owner}/{repo}.git"


def _mapping(library: dict) -> list[dict]:
    result = [{"source": library["path"], "destination": "."}]
    for extra in library.get("extras", []):
        if isinstance(extra, str):
            extra = {"source": extra, "destination": Path(extra).name}
        relative_path(extra["source"])
        relative_path(extra["destination"])
        result.append(dict(extra))
    return result


def _copy_mapping(root: Path, dest: Path, files: list[Path], mapping: list[dict]) -> dict[Path, Path]:
    copied: dict[Path, Path] = {}
    destinations: dict[Path, Path] = {}
    for item in mapping:
        source_rel = relative_path(item["source"])
        target_rel = relative_path(item["destination"])
        original = root / source_rel
        is_file = original.is_file()
        item["kind"] = "file" if is_file else "directory"
        for rel in files:
            if is_file:
                if rel != source_rel:
                    continue
                target = target_rel
            else:
                try:
                    subpath = rel.relative_to(source_rel)
                except ValueError:
                    continue
                target = target_rel / subpath
            previous = destinations.get(target)
            if previous is not None and previous != rel:
                if (root / previous).read_bytes() != (root / rel).read_bytes():
                    raise ValueError(f"Two source files map to {target.as_posix()}")
            output = dest / target
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(root / rel, output)
            copied[rel] = target
            destinations[target] = rel
    return copied


def rewrite_document_links(root: Path, package: Path, copied: dict[Path, Path]) -> None:
    """Relink authored Markdown only; vendor documents remain byte-for-byte."""
    vendor_parts = {"vendor", "upstream", "third_party", "private_crypto"}
    for source_rel, target_rel in copied.items():
        if source_rel.suffix.lower() not in {".md", ".markdown"} or vendor_parts.intersection(source_rel.parts):
            continue
        original = root / source_rel
        content = original.read_text(encoding="utf-8-sig")

        def replace(match: re.Match) -> str:
            wrapped = match.group("url")
            angle = wrapped.startswith("<")
            url = wrapped[1:-1] if angle else wrapped
            if re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", url) or url.startswith(("/", "#", "//")):
                return match.group(0)
            path_part, separator, fragment = url.partition("#")
            path_part, query_separator, query = path_part.partition("?")
            if not path_part:
                return match.group(0)
            resolved = (original.parent / unquote(path_part)).resolve()
            try:
                rel = resolved.relative_to(root.resolve())
            except ValueError:
                return match.group(0)
            local = copied.get(rel)
            if local is None:
                return match.group(0)
            replacement = Path(os.path.relpath(package / local, (package / target_rel).parent)).as_posix()
            replacement += query_separator + query + separator + fragment
            if angle:
                replacement = f"<{replacement}>"
            return match.group("prefix") + replacement + match.group("suffix")

        rewritten = MARKDOWN_LINK.sub(replace, content)
        if rewritten != content:
            (package / target_rel).write_text(rewritten, encoding="utf-8", newline="\n")


def patch_native_dependencies(package: Path) -> list[str]:
    """Change only our root component CMake, never bundled upstream CMake."""
    path = package / "CMakeLists.txt"
    if not path.exists():
        return []
    content = path.read_text(encoding="utf-8")
    changed = []
    pattern = re.compile(r'add_subdirectory\(\s*"?(?:\$\{CMAKE_CURRENT_LIST_DIR\}/)?\.\./'
                         r'(grasp|mqtt|mqtt_agent|task_scheduler)"?\s+"?[^)\n]+"?\s*\)')

    def replace(match: re.Match) -> str:
        name = match.group(1)
        changed.append(name)
        return (f'include("${{CMAKE_CURRENT_LIST_DIR}}/cmake/ESPOSDependencies.cmake")\n'
                f'        espos_require_dependency({name} TARGET {name}::{name})')

    result = pattern.sub(replace, content)
    if changed:
        path.write_text(result, encoding="utf-8", newline="\n")
    return sorted(set(changed))


def _write(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8", newline="\n")


def _dependency_files(package: Path, peers: list[dict]) -> None:
    shutil.copy2(HERE / "templates" / "ESPOSDependencies.cmake", package / "cmake" / "ESPOSDependencies.cmake")
    lines = ["# Full peer commit pins; generated by ESPOS library packaging."]
    for peer in peers:
        key = re.sub(r"[^A-Za-z0-9_]", "_", peer["id"])
        lines.extend([f'set_property(GLOBAL PROPERTY ESPOS_PEER_{key}_REPO "{peer["url"]}")',
                      f'set_property(GLOBAL PROPERTY ESPOS_PEER_{key}_REF "{peer.get("commit", "")}")',
                      f'set_property(GLOBAL PROPERTY ESPOS_PEER_{key}_NAME "{peer["repo"]}")'])
    _write(package / "cmake" / "ESPOSDependencyPins.cmake", "\n".join(lines) + "\n")


SDK_DRIVER_REQUIREMENTS = {
    "adc": ["esp_adc"], "dac": ["esp_driver_dac"], "gptimer": ["esp_driver_gptimer"],
    "gpio": ["esp_driver_gpio"], "ledc": ["esp_driver_ledc", "esp_driver_gpio"],
    "rmt": ["esp_driver_rmt"], "pcnt": ["esp_driver_pcnt"], "i2c": ["esp_driver_i2c"],
    "i2s": ["esp_driver_i2s"], "spi": ["esp_driver_spi"], "twai": ["esp_driver_twai"],
    "uart": ["esp_driver_uart"], "sht4x": ["esp_driver_i2c"],
    "bme680": ["esp_driver_i2c", "esp_rom"],
    "sparkfun_gnss": ["esp_driver_i2c", "esp_driver_gpio", "esp_driver_spi", "esp_driver_uart"],
}


def generate_driver_cmake(package: Path, library: dict, by_id: dict[str, dict]) -> bool:
    sdk = library.get("sdk_component_name", "")
    if not sdk.startswith("espos_driver_"):
        return False
    slug = sdk.removeprefix("espos_driver_")
    is_core = slug == "core"
    peer_requirements = [by_id[key]["sdk_component_name"] for key in library.get("dependency_ids", []) if key in by_id]
    sdk_requirements = library.get("sdk_requires", library.get("sdk_dependencies", SDK_DRIVER_REQUIREMENTS.get(slug, [])))
    requirements = list(dict.fromkeys(peer_requirements + sdk_requirements))
    if is_core:
        content = '''cmake_minimum_required(VERSION 3.22)
if(COMMAND idf_component_register)
    idf_component_register(INCLUDE_DIRS ".")
    target_compile_features(${COMPONENT_LIB} INTERFACE cxx_std_20)
else()
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        project(ESPOSDriverCore LANGUAGES CXX)
    endif()
    add_library(espos_driver_core INTERFACE)
    add_library(espos::driver_core ALIAS espos_driver_core)
    target_include_directories(espos_driver_core INTERFACE "${CMAKE_CURRENT_LIST_DIR}")
    target_compile_features(espos_driver_core INTERFACE cxx_std_20)
endif()
'''
    else:
        original_parts = relative_path(library["path"]).parts
        try:
            alias_parts = original_parts[original_parts.index("Drivers") + 1:]
        except ValueError as error:
            raise ValueError("Driver package path must include Drivers") from error
        # Export the original include spelling, without changing implementation headers.
        for header in sorted(package.glob("*.h")):
            forwarder = package / "include" / Path(*alias_parts) / header.name
            relative = Path(os.path.relpath(header, forwarder.parent)).as_posix()
            _write(forwarder, f'#pragma once\n#include "{relative}"\n')
        sources = [p.relative_to(package).as_posix() for p in sorted(package.glob("*.cpp"))]
        sources += [p.relative_to(package).as_posix() for p in sorted(package.glob("*.c"))]
        quoted_sources = " ".join(f'"{source}"' for source in sources)
        content = ("cmake_minimum_required(VERSION 3.22)\n"
                   "if(NOT COMMAND idf_component_register)\n"
                   '    message(FATAL_ERROR "This driver is an ESP-IDF component. Run tools/test_library.py for host contract tests.")\n'
                   "endif()\n"
                   f"idf_component_register(SRCS {quoted_sources}\n"
                   f'    INCLUDE_DIRS "." "include" REQUIRES {" ".join(requirements)}\n'
                   "    PRIV_REQUIRES esp_timer freertos)\n"
                   f'target_compile_features(${{COMPONENT_LIB}} {"PUBLIC" if sources else "INTERFACE"} cxx_std_20)\n')
        if slug == "bme680":
            content += '''
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(bosch_bme68x
    URL https://codeload.github.com/boschsensortec/BME68x_SensorAPI/zip/refs/tags/v4.4.8
    URL_HASH SHA256=2a95115e61407422e85a59bf574c65d7339138620bf2cf8594a2ecdf2b352fae)
FetchContent_MakeAvailable(bosch_bme68x)
target_sources(${COMPONENT_LIB} PRIVATE "${bosch_bme68x_SOURCE_DIR}/bme68x.c")
target_include_directories(${COMPONENT_LIB} PRIVATE "${bosch_bme68x_SOURCE_DIR}")
target_compile_definitions(${COMPONENT_LIB} PRIVATE BME68X_INTF_RET_TYPE=int)
'''
        elif slug in {"sparkfun_gnss", "gnss"}:
            content += '''
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(sparkfun_ublox_gnss_v4
    URL https://codeload.github.com/sparkfun/SparkFun_u-blox_GNSS_v4/zip/refs/tags/v4.1.1
    URL_HASH SHA256=dc16d82cf251ce6d4ef8b330f5b3668dbb0ad6fa2a46293058daceae89d574d9
    SOURCE_SUBDIR src)
FetchContent_MakeAvailable(sparkfun_ublox_gnss_v4)
target_sources(${COMPONENT_LIB} PRIVATE
    "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/u-blox_GNSS.cpp"
    "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/sfe_debug.cpp"
    "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src/sfe_bus_esp_idf.cpp")
target_include_directories(${COMPONENT_LIB} PRIVATE "${sparkfun_ublox_gnss_v4_SOURCE_DIR}/src")
'''
    _write(package / "CMakeLists.txt", content)
    return True


def discover_suites(root: Path, copied: dict[Path, Path]) -> list[dict]:
    suites = []
    for original, destination in copied.items():
        if original.name != "CMakeLists.txt" or not {"tests", "test"}.intersection(original.parts):
            continue
        if {"vendor", "upstream", "third_party", "firmware", "esp_idf", "main", "fakes"}.intersection(original.parts):
            continue
        content = (root / original).read_text(encoding="utf-8", errors="replace")
        if "project(" not in content or "idf.cmake" in content or "$ENV{IDF_PATH}" in content:
            continue
        integration = []
        if "LVGL_UI_Creator" in content or "ESPOSProjectCreator" in content:
            integration.append("Optional real-widget coverage uses ESPOS desktop LVGL assets/prebuilt library")
        suites.append({"source": original.parent.as_posix(), "package": destination.parent.as_posix(),
                       "integration_notes": integration})
    return sorted(suites, key=lambda suite: suite["source"])


def package_libraries(root: Path, manifest: dict, output: Path, locks: dict[str, str] | None = None,
                      only: set[str] | None = None) -> list[Path]:
    root = root.resolve()
    output = output.resolve()
    locks = locks or {}
    verified = verified_upstream_files(root, manifest)
    files = sorted(set(git_snapshot_files(root)) | set(verified), key=lambda p: p.as_posix())
    libraries = manifest["libraries"]
    by_id = {library["id"]: library for library in libraries}
    if len(by_id) != len(libraries):
        raise ValueError("Library IDs must be unique")
    unknown = (only or set()) - by_id.keys()
    if unknown:
        raise ValueError(f"Unknown library IDs: {', '.join(sorted(unknown))}")
    peers = [{"id": library["id"], "repo": library["repo"], "path": library["path"],
              "sdk_component_name": library.get("sdk_component_name", library["id"]),
              "dependency_ids": library.get("dependency_ids", []),
              "test_dependency_ids": library.get("test_dependency_ids", []),
              "url": _repo_url(manifest["owner"], library["repo"]),
              "commit": locks.get(library["id"], "")} for library in libraries]
    output.mkdir(parents=True, exist_ok=True)
    packages = []
    for library in libraries:
        if only is not None and library["id"] not in only:
            continue
        _repo_url(manifest["owner"], library["repo"])
        package = output / library["repo"]
        package.mkdir(exist_ok=False)
        mappings = _mapping(library)
        copied = _copy_mapping(root, package, files, mappings)
        if not copied:
            raise ValueError(f"No exportable source files for {library['id']}")
        rewrite_document_links(root, package, copied)
        native_dependencies = patch_native_dependencies(package)
        generated_driver = generate_driver_cmake(package, library, by_id)
        (package / "cmake").mkdir(exist_ok=True)
        _dependency_files(package, peers)
        (package / "tools").mkdir(exist_ok=True)
        shutil.copy2(HERE / "templates" / "test_library.py", package / "tools" / "test_library.py")
        suites = discover_suites(root, copied)
        test_dependencies = set(library.get("test_dependency_ids", []))
        for suite in suites:
            text = (root / relative_path(suite["source"]) / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
            for key in by_id:
                if key != library["id"] and (f"/components/{key}" in text or f"../{key}" in text or f"{key}_root" in text):
                    test_dependencies.add(key)
        metadata = {"version": 1, "source_project": "ESP-OS", "source_root": manifest.get("source_root", "ESPOS"),
                    "library": library, "mappings": mappings, "peers": peers, "test_suites": suites,
                    "native_dependency_ids": native_dependencies, "test_dependency_ids": sorted(test_dependencies),
                    "generated_driver_cmake": generated_driver}
        _write(package / ".espos-library.json", json.dumps(metadata, indent=2, ensure_ascii=False) + "\n")
        readme = package / "README.md"
        if not readme.exists():
            _write(readme, f'# {library.get("display_name", library["repo"])}\n\n'
                   f'Extracted from `{library["path"]}` in [ESP-OS]({manifest.get("parent_repository", "https://github.com/" + manifest["owner"] + "/ESPOS")}).\n\n'
                   'See [package usage and verification](PACKAGE.md) for dependencies, SDK integration and tests.\n')
        _write(package / "PACKAGE.md", package_document(manifest, library, by_id, suites, native_dependencies, generated_driver))
        if not (package / ".gitattributes").exists():
            _write(package / ".gitattributes", "# Preserve exact upstream inventory bytes on every platform.\n* -text\n")
        ignore = package / ".gitignore"
        existing_ignore = ignore.read_text(encoding="utf-8") if ignore.exists() else ""
        ignore_content = existing_ignore.rstrip() + ("\n\n" if existing_ignore else "") + PACKAGE_IGNORE
        pinned = []
        for source in verified:
            try:
                pinned.append(source.relative_to(relative_path(library["path"])).as_posix())
            except ValueError:
                continue
        if pinned:
            ignore_content += "\n# Preserve verified upstream inventory assets\n" + "\n".join("!/" + path for path in pinned) + "\n"
        _write(ignore, ignore_content)
        packages.append(package)
    return packages


def package_document(manifest: dict, library: dict, by_id: dict, suites: list[dict], native: list[str], driver: bool) -> str:
    name = library.get("display_name", library["repo"])
    sdk = library.get("sdk_component_name", library["id"])
    dependencies = library.get("dependency_ids", [])
    deps = "\n".join(f'- [{by_id[key]["repo"]}](https://github.com/{manifest["owner"]}/{by_id[key]["repo"]}) '
                     f'(ESP-IDF component `{by_id[key].get("sdk_component_name", key)}`)' for key in dependencies if key in by_id)
    content = f'''# {name}: package usage

This repository preserves the current `{library["path"]}` source from
[ESP-OS]({manifest.get("parent_repository", "https://github.com/" + manifest["owner"] + "/ESPOS")}), together with its listed
documentation, examples and test fixtures. `.espos-library.json` records their
original paths. Vendored source inventories, notices and licenses retain their
upstream ownership. This extraction does not grant a new license; consult the
existing license and notice files before redistributing any source.

## Dependencies

{deps or "No peer ESP-OS library is declared. SDK and bundled third-party requirements remain in CMakeLists.txt."}

## ESP-IDF integration

Put this checkout in your project's `components/{sdk}` directory, or clone it
into a directory named `{sdk}` and add that path to `EXTRA_COMPONENT_DIRS`
before including ESP-IDF's project CMake. ESP-IDF uses the checkout directory's
basename as its component name, so retain this canonical name. Add `{sdk}`
to the consuming component's `REQUIRES` (public headers) or `PRIV_REQUIRES`
(implementation only). Put each peer component above in a directory named for
its listed ESP-IDF component, including when using `EXTRA_COMPONENT_DIRS`.
ESP-OS drivers export their original include spellings through `include/`.
The original ESP-OS `Drivers` aggregate may also compile the same sources;
choose one integration method to avoid compiling a driver twice.
Preserved examples retain their original ESP-OS relative paths. Run those
projects in an ESP-OS checkout with this package installed at its recorded
source path; their CMake project directories are integration examples rather
than direct standalone build entry points.

'''
    if native:
        content += '''## Native CMake build

```sh
cmake -S . -B build -DESPOS_COMPONENTS_DIR=/path/to/peer/checkouts
cmake --build build --config Release
```

Existing dependency targets are reused. Otherwise the resolver checks adjacent
component/repository checkouts, then `ESPOS_COMPONENTS_DIR`. To explicitly allow
network retrieval of peer repositories, set `-DESPOS_FETCH_DEPENDENCIES=ON`;
retrieval requires a full commit pin in `cmake/ESPOSDependencyPins.cmake` and
fails when no pin is recorded. Bundled upstream CMake files are unchanged.
On Windows, `git -c core.autocrlf=false clone ...` also preserves the exact
bytes checked by upstream inventory tests.

'''
    elif driver and sdk != "espos_driver_core":
        content += "This driver builds against ESP-IDF; host tests compile the real implementation against their SDK contract fixtures.\n\n"
    content += '''## Tests

```sh
python tools/test_library.py --list
python tools/test_library.py --espos-root /path/to/ESP-OS
```

The runner creates an isolated ESP-OS-shaped workspace and restores the original
fixture paths before running CMake, building, and invoking CTest. An explicit
ESP-OS checkout supplies integration assets and peers. It accepts either the
outer repository or its inner `ESPOS` directory, and does not edit that checkout.
Use `--suite` to select one listed suite and `--configure-only` to inspect CMake
configuration without building. `--fetch-dependencies` can instead fetch the
declared peer closure at recorded full commit pins; suites needing other ESP-OS
integration assets still require `--espos-root`. Fetching is opt in.
Some documentation contracts verify links to the broader ESP-OS guides and
require `--espos-root` even when the C++ contracts have no peer dependencies.

'''
    if suites:
        content += "Included native suite paths:\n\n" + "\n".join(f'- `{suite["package"]}` (original `{suite["source"]}`)' for suite in suites) + "\n"
        integration_notes = list(dict.fromkeys(note for suite in suites for note in suite.get("integration_notes", [])))
        for note in integration_notes:
            content += f"\nIntegration prerequisite: {note}. Supply `--espos-root` for this coverage.\n"
    else:
        content += "No standalone native CMake suite was identified. Existing firmware examples and tests remain available with their documented SDK/hardware prerequisites.\n"
    return content


def update_locks(output: Path, locks: dict[str, str]) -> int:
    count = 0
    for path in sorted(output.glob("*/.espos-library.json")):
        metadata = json.loads(path.read_text(encoding="utf-8"))
        for peer in metadata["peers"]:
            if peer["id"] in locks:
                peer["commit"] = locks[peer["id"]]
        _write(path, json.dumps(metadata, indent=2, ensure_ascii=False) + "\n")
        _dependency_files(path.parent, metadata["peers"])
        count += 1
    return count


def refresh_generated(root: Path, manifest: dict, output: Path) -> int:
    """Refresh review fixes before publishing; never change authored source bytes."""
    by_id = {library["id"]: library for library in manifest["libraries"]}
    verified = verified_upstream_files(root, manifest)
    count = 0
    for metadata_path in sorted(output.glob("*/.espos-library.json")):
        package = metadata_path.parent
        metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
        library = by_id[metadata["library"]["id"]]
        library_path = relative_path(library["path"])
        pinned = []
        for source in verified:
            try:
                local = source.relative_to(library_path)
            except ValueError:
                continue
            target = package / local
            if not target.exists():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(root / source, target)
            pinned.append(local.as_posix())
        # Preserve declared peer commits and refresh only tooling and documents.
        _dependency_files(package, metadata["peers"])
        shutil.copy2(HERE / "templates" / "test_library.py", package / "tools" / "test_library.py")
        generated_driver = generate_driver_cmake(package, library, by_id)
        metadata["generated_driver_cmake"] = generated_driver
        _write(metadata_path, json.dumps(metadata, indent=2, ensure_ascii=False) + "\n")
        _write(package / "PACKAGE.md", package_document(manifest, library, by_id, metadata["test_suites"], metadata["native_dependency_ids"], generated_driver))
        ignore = package / ".gitignore"
        existing = ignore.read_text(encoding="utf-8") if ignore.exists() else ""
        if "# Local build products, SDK caches and generated settings" not in existing:
            existing = existing.rstrip() + "\n\n" + PACKAGE_IGNORE
        elif PACKAGE_IGNORE not in existing:
            existing = existing[:existing.index("# Local build products, SDK caches and generated settings")] + PACKAGE_IGNORE
        if pinned:
            existing = existing.split("# Preserve verified upstream inventory assets", 1)[0].rstrip() + "\n\n"
            existing += "# Preserve verified upstream inventory assets\n" + "\n".join("!/" + path for path in pinned) + "\n"
        _write(ignore, existing)
        count += 1
    return count


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=HERE.parents[2])
    parser.add_argument("--manifest", type=Path, default=HERE / "libraries.json")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--dependency-locks", type=Path)
    parser.add_argument("--update-locks", action="store_true", help="Update pins in already-created snapshots only")
    parser.add_argument("--refresh-generated", action="store_true", help="Refresh generated tooling/docs and recover verified upstream assets in existing snapshots")
    parser.add_argument("--only", nargs="+", help="Only package these library IDs")
    args = parser.parse_args()
    locks = load_locks(args.dependency_locks)
    if args.update_locks:
        if not locks:
            parser.error("--update-locks requires --dependency-locks")
        count = update_locks(args.output.resolve(), locks)
        print(f"Updated dependency pins in {count} packages")
        return 0
    manifest = json.loads(args.manifest.read_text(encoding="utf-8-sig"))
    if args.refresh_generated:
        count = refresh_generated(args.root.resolve(), manifest, args.output.resolve())
        print(f"Refreshed generated support in {count} packages")
        return 0
    packages = package_libraries(args.root, manifest, args.output, locks, set(args.only) if args.only else None)
    print(f"Prepared {len(packages)} library packages in {args.output.resolve()}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        # Do not echo subprocess output: authentication helpers can include credentials.
        print(f"Packaging failed: {error if not isinstance(error, subprocess.CalledProcessError) else 'Git inventory command failed'}", file=sys.stderr)
        raise SystemExit(1)

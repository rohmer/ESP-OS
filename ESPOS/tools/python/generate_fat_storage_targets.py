#!/usr/bin/env python3
"""Generate Project Creator's FAT pin table from fat_storage_targets.json.

The JSON is the shared source used directly by espos_config.py. Run this script
after reviewing an ESP-IDF capability change; ``--check`` verifies that the
checked-in C++ table still matches it, without requiring an SDK installation.
``--verify-sdk PATH`` also compares the recorded SDK source file digests.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path


DEFAULT_JSON = Path(__file__).with_name("fat_storage_targets.json")
DEFAULT_HEADER = Path(__file__).parent.parent / "ESPOSProjectCreator/include/FatStorageTargets.h"
SIGNALS = ("clk", "cmd", "d0", "d1", "d2", "d3")


def render(source: Path) -> str:
    # Keep the generated table stable across Git's Windows CRLF conversion.
    raw = source.read_text(encoding="utf-8").encode("utf-8")
    data = json.loads(raw)
    if data["schema_version"] != 1:
        raise ValueError("unsupported FAT target schema version")
    entries = []
    for name, target in data["targets"].items():
        count = target["gpio_pin_count"]
        masks = [int(target[key], 0) for key in (
            "gpio_valid_mask", "gpio_output_mask", "gpio_reserved_mask", "gpio_optional_memory_mask")]
        valid, output, reserved, optional = masks
        if not 0 < count <= 64 or valid >> count or (output | reserved | optional) & ~valid:
            raise ValueError(f"{name}: invalid GPIO masks")
        hosts = target["spi_hosts"]
        if hosts not in ([2], [2, 3]):
            raise ValueError(f"{name}: unsupported SPI host list")
        slots = []
        for slot in ("0", "1"):
            pins = [target["sdmmc_slots"][slot][signal] for signal in SIGNALS]
            if any(pin != -1 and (pin < 0 or pin >= count or not (output & (1 << pin))) for pin in pins):
                raise ValueError(f"{name}: invalid SDMMC slot {slot} routes")
            if len([pin for pin in pins if pin >= 0]) != len(set(pin for pin in pins if pin >= 0)):
                raise ValueError(f"{name}: duplicate SDMMC slot {slot} routes")
            slots.append("Pins{" + ", ".join(map(str, pins)) + "}")
        if target["sdmmc"]:
            if target["sdmmc_default_slot"] not in (0, 1):
                raise ValueError(f"{name}: invalid default SDMMC slot")
            if not target["sdmmc_gpio_matrix"] and any(
                    pin < 0 for slot in target["sdmmc_slots"].values() for pin in slot.values()):
                raise ValueError(f"{name}: fixed SDMMC routes must be complete")
        elif target["sdmmc_default_slot"] != -1 or target["sdmmc_gpio_matrix"]:
            raise ValueError(f"{name}: inconsistent SDMMC capabilities")
        fmt_bool = lambda value: "true" if value else "false"
        entries.append(
            "    Target{" + json.dumps(name) + f", {count}, "
            + ", ".join(f"0x{mask:016X}ULL" for mask in masks) + ", "
            + f"{fmt_bool(target['sdmmc'])}, {target['sdmmc_default_slot']}, "
            + f"{fmt_bool(target['sdmmc_gpio_matrix'])}, {fmt_bool(3 in hosts)}, "
            + "{{" + ", ".join(slots) + "}}},")
    digest = hashlib.sha256(raw).hexdigest()
    return "\n".join([
        "// Generated from tools/python/fat_storage_targets.json; do not edit.",
        "// Regenerate: python tools/python/generate_fat_storage_targets.py",
        f"// Source SHA-256: {digest}",
        "#pragma once", "", "#include <array>", "#include <cstdint>", "#include <string_view>", "",
        "namespace espos::creator::fat_targets {", "",
        "struct Pins { int clk, cmd, d0, d1, d2, d3; };", "",
        "struct Target {",
        "    const char* id;",
        "    int gpio_count;",
        "    std::uint64_t valid_mask;",
        "    std::uint64_t output_mask;",
        "    // SDK default quad-flash routes, not a universal board reservation list.",
        "    std::uint64_t reserved_mask;",
        "    // Advisory: optional default PSRAM CS1 / octal-memory routes.",
        "    std::uint64_t optional_memory_mask;",
        "    bool sdmmc;",
        "    int sdmmc_default_slot;",
        "    bool sdmmc_gpio_matrix;",
        "    bool spi3;",
        "    // Fixed IOMUX routes only; GPIO-matrix slots can be freely configured.",
        "    std::array<Pins, 2> sdmmc_slots;",
        "};", "",
        f"inline constexpr std::array<Target, {len(entries)}> targets = {{{{",
        *entries, "}};", "",
        "inline constexpr const Target* find(std::string_view id) {",
        "    for (const auto& target : targets) {",
        "        if (id == target.id) return &target;",
        "    }",
        "    return nullptr;",
        "}", "", "} // namespace espos::creator::fat_targets", "",
    ])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_JSON)
    parser.add_argument("--header", type=Path, default=DEFAULT_HEADER)
    parser.add_argument("--check", action="store_true", help="fail if the header needs regeneration")
    parser.add_argument("--verify-sdk", type=Path, metavar="IDF_ROOT", help="verify recorded source file hashes")
    args = parser.parse_args()
    try:
        expected = render(args.source)
        if args.verify_sdk:
            data = json.loads(args.source.read_bytes())
            for entry in data["source_files"]:
                path = args.verify_sdk / entry["path"]
                if hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]:
                    raise ValueError(f"SDK source changed; review FAT capabilities: {entry['path']}")
        if args.check:
            if not args.header.is_file() or args.header.read_text(encoding="utf-8") != expected:
                raise ValueError(f"generated FAT target header is stale: {args.header}")
            print("FAT target capability table matches its shared JSON source.")
        else:
            args.header.write_text(expected, encoding="utf-8", newline="\n")
            print(f"Wrote {args.header}")
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

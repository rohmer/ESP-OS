#!/usr/bin/env python3
"""Validate ESPOS YAML and generate its native ESP-IDF startup code."""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import stat
import sys
import tempfile
import uuid

from boot_screen_assets import Logo, LogoError, read_png

try:
    import yaml
except ImportError:
    raise SystemExit("Install the configuration dependency with python -m pip install -r tools/python/requirements.txt")


PROJECT_ROOT = Path(__file__).resolve().parents[2]
UUID_NAMESPACE = uuid.UUID("f463bbfc-7170-59c3-b772-5404e0dc8994")
IDENTIFIER = re.compile(r"[A-Za-z][A-Za-z0-9_]*\Z")
NODE_NAME = re.compile(r"[a-z0-9][a-z0-9_-]{0,62}\Z")
VALID_GPIO_PINS = set(range(49)) - {22, 23, 24, 25, 46}


class ConfigError(ValueError):
    pass


class UniqueKeyLoader(yaml.SafeLoader):
    def construct_mapping(self, node, deep=False):
        self.flatten_mapping(node)
        mapping = {}
        for key_node, value_node in node.value:
            key = self.construct_object(key_node, deep=deep)
            try:
                duplicate = key in mapping
            except TypeError as error:
                raise yaml.constructor.ConstructorError(
                    "while reading a mapping", node.start_mark,
                    "mapping keys must be scalar values", key_node.start_mark,
                ) from error
            if duplicate:
                raise yaml.constructor.ConstructorError(
                    "while reading a mapping", node.start_mark,
                    f"duplicate key {key!r}", key_node.start_mark,
                )
            mapping[key] = self.construct_object(value_node, deep=deep)
        return mapping


@dataclass(frozen=True)
class Platform:
    class_name: str
    directory: str
    default_address: int

    @property
    def header(self):
        return f"I2C/{self.directory}/{self.class_name}.h"

    @property
    def source(self):
        return PROJECT_ROOT / "components" / "Drivers" / "I2C" / self.directory / f"{self.class_name}.cpp"


PLATFORMS = {
    "sparkfun_gnss": Platform("SparkFunGnssDriver", "SparkFunGnssDriver", 0x42),
    "bme680": Platform("Bme680Driver", "Bme680Driver", 0x77),
    "sht4x": Platform("Sht4xDriver", "Sht4xDriver", 0x44),
}


@dataclass(frozen=True)
class Bus:
    id: str
    sda: int
    scl: int
    frequency: int
    pullups: bool


@dataclass(frozen=True)
class Driver:
    platform: str
    id: str
    i2c_id: str
    address: int
    uuid: uuid.UUID


@dataclass(frozen=True)
class FatSdmmc:
    width: int = 1
    slot: int = -1
    clk: int = -1
    cmd: int = -1
    d0: int = -1
    d1: int = -1
    d2: int = -1
    d3: int = -1


@dataclass(frozen=True)
class FatSdspi:
    host: int = 2
    clk: int = -1
    mosi: int = -1
    miso: int = -1
    cs: int = -1


@dataclass(frozen=True)
class FatStorage:
    backend: str = "internal_flash"
    mount_path: str = "/fat"
    partition_label: str = "storage"
    partition_size_kib: int = 512
    sdmmc: FatSdmmc = FatSdmmc()
    sdspi: FatSdspi = FatSdspi()
    content_directory: str = ""


BOOT_COLORS = (
    ("background", 0x091722), ("title", 0xF1F7FB), ("text", 0xD4E0E8),
    ("muted", 0x7E9AA9), ("bar_background", 0x203542),
    ("bar", 0x45CDB1), ("error", 0xF17979),
)


@dataclass(frozen=True)
class BootScreen:
    title: str = "ESP-OS"
    logo: str = ""
    colors: tuple[tuple[str, int], ...] = BOOT_COLORS
    image: Logo | None = None


@dataclass(frozen=True)
class Configuration:
    name: str
    buses: tuple[Bus, ...]
    drivers: tuple[Driver, ...]
    lvgl_enabled: bool = False
    profile: str = "full"
    wifi_enabled: bool = True
    core_mqtt: bool = False
    core_mqtt_agent: bool = False
    core_sntp: bool = False
    core_json: bool = False
    core_pkcs11: bool = False
    task_scheduler: bool = False
    grasp: bool = True
    vault: bool = False
    amqp: bool = False
    coap: bool = False
    dds: bool = False
    lwm2m: bool = False
    websocket: bool = False
    fat_filesystem: bool = False
    trace_enabled: bool = False
    trace_buffer_events: int = 1024
    trace_stream: bool = False
    fat_storage: FatStorage | None = None
    target: str = "esp32s3"
    boot_screen: BootScreen = BootScreen()


# ESPOS_OPTIONAL_CORE_LIBRARIES v1
# ESPOS_APPLICATION_LIBRARIES v1
# ESPOS_COAP_LIBRARY v1
# ESPOS_DDS_LIBRARY v1
# ESPOS_LWM2M_LIBRARY v1
# ESPOS_WEBSOCKET_LIBRARY v1
# ESPOS_FAT_FILESYSTEM_LIBRARY v1
# ESPOS_FAT_STORAGE_CONFIGURATION v1
# ESPOS_FAT_STORAGE_AUTOSTART v1
# ESPOS_FAT_CONTENT_IMAGE v1
CORE_LIBRARIES = ("core_mqtt", "core_mqtt_agent", "core_sntp", "core_json", "core_pkcs11",
                  "task_scheduler", "grasp", "vault", "amqp", "coap", "dds", "lwm2m", "websocket", "fat_filesystem")
LIBRARY_DEFAULTS = {"grasp": True}
# ESPOS_TRACE_CONFIGURATION v1
# ESPOS_BOOT_SCREEN_CONFIGURATION v1


def mapping(value, path, allowed, required=()):
    if not isinstance(value, dict) or any(not isinstance(key, str) for key in value):
        raise ConfigError(f"{path} must be a mapping with string keys")
    unknown = sorted(set(value) - set(allowed))
    if unknown:
        raise ConfigError(f"{path}: unknown key {unknown[0]!r}")
    missing = sorted(set(required) - set(value))
    if missing:
        raise ConfigError(f"{path}.{missing[0]} is required")
    return value


def sequence(value, path):
    if not isinstance(value, list):
        raise ConfigError(f"{path} must be a list")
    return value


def identifier(value, path):
    if not isinstance(value, str) or not IDENTIFIER.fullmatch(value):
        raise ConfigError(f"{path} must start with a letter and contain only ASCII letters, digits, or underscores")
    return value


def integer(value, path, minimum, maximum):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ConfigError(f"{path} must be an integer from {minimum} to {maximum}")
    return value


def validate_fat_content_directory(directory, long_names=True, max_name=255, max_bytes=None):
    """Inspect the source without following symlinks or filesystem redirects.

    Called on configure and immediately before each native SDK image build so
    newly added links/names fail before the generator can read their contents.
    A byte-count lower bound catches huge trees before native full-file reads;
    the native image writer checks exact FAT metadata and allocation overhead.
    """
    root = Path(directory)
    try:
        for component in (root, *root.parents):
            attributes = component.lstat()
            if stat.S_ISLNK(attributes.st_mode) or getattr(attributes, "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0):
                raise ConfigError(f"fat_filesystem.content_directory: symbolic links or reparse points are unsupported: {component}")
        if not root.is_dir():
            raise ConfigError(f"fat_filesystem.content_directory must be an existing directory: {root}")
        pending = [root]
        total_bytes = 0
        while pending:
            current = pending.pop()
            names = set()
            with os.scandir(current) as entries:
                for entry in entries:
                    name = entry.name
                    # SDK 6.1's image writer builds its 8.3 aliases with UTF-8
                    # byte padding but counts alias characters. Non-ASCII
                    # basenames can overflow or create invalid LFN checksums.
                    # Contents and the selected host path have no such limit.
                    if not name.isascii():
                        raise ConfigError(f"fat_filesystem.content_directory: ESP-IDF 6.1 native FAT images currently require ASCII filenames (file contents and the host directory path may be Unicode): {entry.path!r}")
                    try:
                        name_units = len(name.encode("utf-16-le")) // 2
                    except UnicodeError as error:
                        raise ConfigError(f"fat_filesystem.content_directory: invalid Unicode name: {entry.path!r}") from error
                    if (name in (".", "..") or name.endswith((" ", ".")) or
                            any(ord(c) < 32 or ord(c) == 127 or c in '<>:"/\\|?*' for c in name) or name_units > max_name):
                        raise ConfigError(f"fat_filesystem.content_directory: unsupported FAT filename: {entry.path!r}")
                    folded = name.casefold()
                    if folded in names:
                        raise ConfigError(f"fat_filesystem.content_directory: filenames collide ignoring case in {current}: {name!r}")
                    names.add(folded)
                    if not long_names and not re.fullmatch(r"[A-Za-z0-9!#$%&'()@^_`{}~-]{1,8}(?:\.[A-Za-z0-9!#$%&'()@^_`{}~-]{1,3})?", name):
                        raise ConfigError(f"fat_filesystem.content_directory: {name!r} requires FAT long filename support (CONFIG_FATFS_LFN_HEAP or STACK)")
                    attributes = entry.stat(follow_symlinks=False)
                    if entry.is_symlink() or getattr(attributes, "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0):
                        raise ConfigError(f"fat_filesystem.content_directory: symbolic links or reparse points are unsupported: {entry.path}")
                    if stat.S_ISDIR(attributes.st_mode):
                        pending.append(Path(entry.path))
                    elif not stat.S_ISREG(attributes.st_mode):
                        raise ConfigError(f"fat_filesystem.content_directory: only regular files and directories are supported: {entry.path}")
                    else:
                        total_bytes += attributes.st_size
                        if max_bytes is not None and total_bytes > max_bytes:
                            raise ConfigError(f"fat_filesystem.content_directory: source files exceed the configured {max_bytes}-byte partition before FAT metadata overhead; select fewer files or a larger partition")
    except OSError as error:
        raise ConfigError(f"fat_filesystem.content_directory cannot be read: {error}") from error


def fat_storage_settings(value, enabled, target, used_pins, base_directory):
    path = "fat_filesystem"
    value = mapping(value, path, {"backend", "mount_path", "partition_label", "partition_size_kib", "sdmmc", "sdspi", "content_directory"})
    backend = value.get("backend", "internal_flash")
    if not isinstance(backend, str) or backend not in ("internal_flash", "sdmmc", "sdspi"):
        raise ConfigError(f"{path}.backend must be internal_flash, sdmmc or sdspi")
    mount_path = value.get("mount_path", "/fat")
    try:
        mount_bytes = mount_path.encode("utf-8") if isinstance(mount_path, str) else b""
    except UnicodeError as error:
        raise ConfigError(f"{path}.mount_path must contain valid Unicode") from error
    if (not isinstance(mount_path, str) or len(mount_bytes) < 2 or
            len(mount_bytes) > 13 or not mount_path.startswith("/") or
            mount_path.endswith("/") or "\\" in mount_path or
            any(ord(c) < 32 or ord(c) == 127 for c in mount_path) or
            any(part in ("", ".", "..") for part in mount_path[1:].split("/"))):
        raise ConfigError(f"{path}.mount_path must be an absolute non-root path of 2..13 UTF-8 bytes without repeated/trailing slashes or dot segments")
    label = value.get("partition_label", "storage")
    if not isinstance(label, str) or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,15}", label):
        raise ConfigError(f"{path}.partition_label must be 1..16 ASCII letters, digits, underscores or hyphens, starting with a letter, digit or underscore")
    size = integer(value.get("partition_size_kib", 512), f"{path}.partition_size_kib", 64, 16384)
    if size % 4:
        raise ConfigError(f"{path}.partition_size_kib must be a multiple of 4 KiB")
    mmc = mapping(value.get("sdmmc", {}), f"{path}.sdmmc", {"width", "slot", "clk", "cmd", "d0", "d1", "d2", "d3"})
    width = integer(mmc.get("width", 1), f"{path}.sdmmc.width", 1, 4)
    if width not in (1, 4):
        raise ConfigError(f"{path}.sdmmc.width must be 1 or 4")
    slot = integer(mmc.get("slot", -1), f"{path}.sdmmc.slot", -1, 1)
    mmc_pins = {name: integer(mmc.get(name, -1), f"{path}.sdmmc.{name}", -1, 63)
                for name in ("clk", "cmd", "d0", "d1", "d2", "d3")}
    sdmmc = FatSdmmc(width=width, slot=slot, **mmc_pins)
    spi = mapping(value.get("sdspi", {}), f"{path}.sdspi", {"host", "clk", "mosi", "miso", "cs"})
    host = integer(spi.get("host", 2), f"{path}.sdspi.host", 2, 3)
    spi_pins = {name: integer(spi.get(name, -1), f"{path}.sdspi.{name}", -1, 63)
                for name in ("clk", "mosi", "miso", "cs")}
    sdspi = FatSdspi(host=host, **spi_pins)
    content = value.get("content_directory", "")
    if not isinstance(content, str) or any(ord(c) < 32 or ord(c) == 127 for c in content) or ";" in content:
        raise ConfigError(f"{path}.content_directory must be a directory path without control characters or semicolons")
    if content:
        if not enabled or backend != "internal_flash":
            raise ConfigError(f"{path}.content_directory requires the FAT library and internal_flash backend; esptool cannot populate an SD card")
        source = Path(content).expanduser()
        if not source.is_absolute():
            source = Path(base_directory) / source
        source = Path(os.path.abspath(source))
        validate_fat_content_directory(source, max_bytes=size * 1024)
        content = source.as_posix()
    result = FatStorage(backend, mount_path, label, size, sdmmc, sdspi, content)
    if enabled and backend != "internal_flash":
        validate_fat_sd_pins(result, target, used_pins)
    return result


def validate_fat_sd_pins(settings, target, used_pins):
    """Use the shipped SDK capability snapshot, never a guessed board pinout."""
    try:
        snapshot = json.loads((Path(__file__).parent / "fat_storage_targets.json").read_text(encoding="utf-8"))
        caps = snapshot["targets"][target]
    except (KeyError, OSError, ValueError) as error:
        raise ConfigError(f"fat_filesystem: no SDK storage capabilities for target {target!r}") from error
    # The shared target schema is generated from ESP-IDF 6.1 SoC capability and
    # SDMMC route headers; Project Creator consumes its corresponding C++ table.
    valid = int(caps["gpio_valid_mask"], 0)
    output = int(caps["gpio_output_mask"], 0)
    reserved = int(caps["gpio_reserved_mask"], 0)
    if settings.backend == "sdmmc":
        if not caps["sdmmc"]:
            raise ConfigError(f"fat_filesystem: target {target} has no SDMMC peripheral; select SDSPI")
        names = ("clk", "cmd", "d0") if settings.sdmmc.width == 1 else ("clk", "cmd", "d0", "d1", "d2", "d3")
        pins = [(name, getattr(settings.sdmmc, name), True) for name in names]
        if not caps["sdmmc_gpio_matrix"]:
            slot = settings.sdmmc.slot if settings.sdmmc.slot >= 0 else caps["sdmmc_default_slot"]
            route = caps["sdmmc_slots"][str(slot)]
            for name, pin, _ in pins:
                if pin != route[name]:
                    raise ConfigError(f"fat_filesystem.sdmmc.{name} must use GPIO{route[name]} for fixed SDMMC slot {slot} on {target}")
    else:
        if settings.sdspi.host not in caps["spi_hosts"]:
            raise ConfigError(f"fat_filesystem.sdspi.host {settings.sdspi.host} is unavailable on {target}")
        pins = [(name, getattr(settings.sdspi, name), name != "miso") for name in ("clk", "mosi", "miso", "cs")]
    active = {}
    for name, pin, requires_output in pins:
        path = f"fat_filesystem.{settings.backend}.{name}"
        if pin < 0 or not valid & (1 << pin) or (requires_output and not output & (1 << pin)):
            raise ConfigError(f"{path} must be a valid {'output-capable ' if requires_output else ''}GPIO on {target}")
        if reserved & (1 << pin):
            raise ConfigError(f"{path}: GPIO{pin} is reserved for the target's default flash interface")
        if pin in active:
            raise ConfigError(f"{path}: GPIO{pin} is already used by {active[pin]}")
        if pin in used_pins:
            raise ConfigError(f"{path}: GPIO{pin} is already used by {used_pins[pin]}")
        active[pin] = path


def validate(document, target="esp32s3", base_directory=None):
    document = mapping(document, "configuration", {"espos", "i2c", "drivers", "lvgl", "wifi", "libraries", "trace", "fat_filesystem", "boot_screen"}, {"espos"})
    node = mapping(document["espos"], "espos", {"name", "profile"}, {"name"})
    name = node["name"]
    if not isinstance(name, str) or not NODE_NAME.fullmatch(name):
        raise ConfigError("espos.name must be 1–63 lowercase ASCII letters, digits, hyphens, or underscores, starting with a letter or digit")
    profile = node.get("profile", "full")
    if not isinstance(profile, str) or profile not in ("minimal", "full"):
        raise ConfigError("espos.profile must be 'minimal' or 'full'")

    wifi = mapping(document.get("wifi", {}), "wifi", {"enabled"})
    wifi_enabled = wifi.get("enabled", profile == "full")
    if type(wifi_enabled) is not bool:
        raise ConfigError("wifi.enabled must be true or false")

    library_settings = mapping(document.get("libraries", {}), "libraries", CORE_LIBRARIES)
    libraries = {}
    for key in CORE_LIBRARIES:
        enabled = library_settings.get(key, LIBRARY_DEFAULTS.get(key, False))
        if type(enabled) is not bool:
            raise ConfigError(f"libraries.{key} must be true or false")
        libraries[key] = enabled
    # MQTT Agent wraps the coreMQTT state machine; it always needs that library.
    libraries["core_mqtt"] |= libraries["core_mqtt_agent"]
    # Full-profile keyboard/trie startup requires the named-task wrapper.
    # The independent boot cron service remains built in for both profiles.
    libraries["task_scheduler"] |= profile == "full"
    # These libraries own dynamic storage through Grasp, even when its own
    # checkbox was explicitly cleared before selecting a dependent library.
    libraries["grasp"] |= libraries["vault"] or libraries["amqp"] or libraries["coap"] or libraries["dds"] or libraries["lwm2m"] or libraries["websocket"]

    trace = mapping(document.get("trace", {}), "trace", {"enabled", "buffer_events", "stream"})
    trace_enabled = trace.get("enabled", False)
    trace_stream = trace.get("stream", False)
    for key, value in (("enabled", trace_enabled), ("stream", trace_stream)):
        if type(value) is not bool:
            raise ConfigError(f"trace.{key} must be true or false")
    trace_buffer_events = integer(trace.get("buffer_events", 1024), "trace.buffer_events", 128, 4096)

    lvgl = mapping(document.get("lvgl", {}), "lvgl", {"enabled"})
    lvgl_enabled = lvgl.get("enabled", False)
    if type(lvgl_enabled) is not bool:
        raise ConfigError("lvgl.enabled must be true or false")
    # Display buffers and generated UI JSON documents use Grasp, even when the
    # application does not explicitly select the library.
    libraries["grasp"] |= lvgl_enabled
    boot_screen = boot_screen_settings(document.get("boot_screen", {}), base_directory or Path.cwd())

    bus_entries = sequence(document.get("i2c", []), "i2c")
    driver_entries = sequence(document.get("drivers", []), "drivers")
    if profile == "minimal":
        if lvgl_enabled:
            raise ConfigError("lvgl.enabled requires espos.profile: full")
        if bus_entries:
            raise ConfigError("i2c requires espos.profile: full")
        if driver_entries:
            raise ConfigError("drivers requires espos.profile: full")

    buses = []
    used_ids = set()
    used_pins = {}
    if len(bus_entries) > 2:
        raise ConfigError("i2c supports at most two buses on ESP32-S3")
    for index, entry in enumerate(bus_entries):
        path = f"i2c[{index}]"
        entry = mapping(entry, path, {"id", "sda", "scl", "frequency", "pullups"}, {"id", "sda", "scl"})
        bus_id = identifier(entry["id"], f"{path}.id")
        if bus_id in used_ids:
            raise ConfigError(f"{path}.id duplicates {bus_id!r}")
        used_ids.add(bus_id)
        pins = []
        for key in ("sda", "scl"):
            pin_path = f"{path}.{key}"
            pin = integer(entry[key], pin_path, 0, 48)
            if pin not in VALID_GPIO_PINS:
                raise ConfigError(f"{pin_path}: GPIO{pin} cannot be used for I2C on ESP32-S3")
            if pin in used_pins:
                raise ConfigError(f"{pin_path}: GPIO{pin} is already used by {used_pins[pin]}")
            used_pins[pin] = pin_path
            pins.append(pin)
        frequency = integer(entry.get("frequency", 100000), f"{path}.frequency", 10000, 400000)
        pullups = entry.get("pullups", True)
        if type(pullups) is not bool:
            raise ConfigError(f"{path}.pullups must be true or false")
        buses.append(Bus(bus_id, pins[0], pins[1], frequency, pullups))

    bus_ids = {bus.id for bus in buses}
    drivers = []
    used_uuids = set()
    used_addresses = set()
    for index, entry in enumerate(driver_entries):
        path = f"drivers[{index}]"
        entry = mapping(entry, path, {"platform", "id", "i2c_id", "address", "uuid"}, {"platform", "id", "i2c_id"})
        platform = entry["platform"]
        if not isinstance(platform, str) or platform not in PLATFORMS:
            raise ConfigError(f"{path}.platform must be one of {', '.join(PLATFORMS)}")
        driver_id = identifier(entry["id"], f"{path}.id")
        if driver_id in used_ids:
            raise ConfigError(f"{path}.id duplicates {driver_id!r}")
        used_ids.add(driver_id)
        bus_id = identifier(entry["i2c_id"], f"{path}.i2c_id")
        if bus_id not in bus_ids:
            raise ConfigError(f"{path}.i2c_id refers to unknown bus {bus_id!r}")
        address = integer(entry.get("address", PLATFORMS[platform].default_address), f"{path}.address", 0x08, 0x77)
        if (bus_id, address) in used_addresses:
            raise ConfigError(f"{path}.address duplicates 0x{address:02x} on bus {bus_id!r}")
        used_addresses.add((bus_id, address))
        if "uuid" in entry:
            try:
                if not isinstance(entry["uuid"], str):
                    raise ValueError
                driver_uuid = uuid.UUID(entry["uuid"])
            except ValueError as error:
                raise ConfigError(f"{path}.uuid must be a valid UUID string") from error
        else:
            driver_uuid = uuid.uuid5(UUID_NAMESPACE, f"{name}/{driver_id}")
        if driver_uuid in used_uuids:
            raise ConfigError(f"{path}.uuid duplicates {driver_uuid}")
        used_uuids.add(driver_uuid)
        drivers.append(Driver(platform, driver_id, bus_id, address, driver_uuid))
    fat_storage = (fat_storage_settings(document["fat_filesystem"], libraries["fat_filesystem"], target, used_pins, base_directory or Path.cwd())
                   if "fat_filesystem" in document else None)
    return Configuration(name, tuple(buses), tuple(drivers), lvgl_enabled=lvgl_enabled,
                         profile=profile, wifi_enabled=wifi_enabled, **libraries,
                         trace_enabled=trace_enabled, trace_buffer_events=trace_buffer_events,
                         trace_stream=trace_enabled and trace_stream,
                         fat_storage=fat_storage, target=target, boot_screen=boot_screen)


def load_configuration(path, target="esp32s3"):
    with path.open("r", encoding="utf-8") as source:
        return validate(yaml.load(source, Loader=UniqueKeyLoader), target, path.resolve().parent)


def boot_screen_settings(value, base_directory):
    value = mapping(value, "boot_screen", {"title", "logo", "colors"})
    title = value.get("title", "ESP-OS")
    try:
        valid_title = (isinstance(title, str) and bool(title.strip()) and
                       len(title.encode("utf-8")) <= 96 and
                       not any(ord(character) < 32 or 127 <= ord(character) <= 159 for character in title))
    except UnicodeError:
        valid_title = False
    if not valid_title:
        raise ConfigError("boot_screen.title must be nonempty UTF-8 text of at most 96 bytes without control characters")
    color_values = mapping(value.get("colors", {}), "boot_screen.colors", {key for key, _ in BOOT_COLORS})
    colors = []
    for key, default in BOOT_COLORS:
        color = color_values.get(key, f"#{default:06x}")
        if not isinstance(color, str) or not re.fullmatch(r"#[0-9A-Fa-f]{6}", color):
            raise ConfigError(f"boot_screen.colors.{key} must be a quoted #RRGGBB color")
        colors.append((key, int(color[1:], 16)))
    logo = value.get("logo", "")
    if not isinstance(logo, str) or any(ord(character) < 32 for character in logo):
        raise ConfigError("boot_screen.logo must be a PNG file path or an empty string")
    image = None
    if logo:
        logo_path = Path(logo)
        if not logo_path.is_absolute():
            logo_path = Path(base_directory) / logo_path
        try:
            logo_path = logo_path.resolve(strict=True)
            image = read_png(logo_path)
        except (LogoError, OSError, ValueError) as error:
            raise ConfigError(f"boot_screen.logo: {error}") from error
        logo = logo_path.as_posix()
    return BootScreen(title, logo, tuple(colors), image)


def cpp_source(config):
    headers = sorted({PLATFORMS[driver.platform].header for driver in config.drivers})
    lines = [
        "// Generated by tools/python/espos_config.py.",
        '#include "ConfiguredDrivers.h"',
        '#include "ConfigurationRuntime.h"',
    ]
    lines.extend(f'#include "{header}"' for header in headers)
    lines.extend([
        "", "namespace espos {", "esp_err_t initialize_configured_drivers_checked()", "{",
        "    static const esp_err_t result = []() -> esp_err_t {",
    ])
    for bus in config.buses:
        lines.append(
            f"        const auto bus_{bus.id} = detail::create_i2c_bus("
            f"{json.dumps(bus.id)}, {bus.sda}, {bus.scl}, {bus.frequency}, {str(bus.pullups).lower()});"
        )
        lines.append(f"        if (bus_{bus.id}.status != ESP_OK) return bus_{bus.id}.status;")
    for index, driver in enumerate(config.drivers):
        platform = PLATFORMS[driver.platform]
        uuid_bytes = ", ".join(f"0x{byte:02x}" for byte in driver.uuid.bytes)
        lines.append(
            f"        const auto driver_status_{index} = detail::add_i2c_driver<{platform.class_name}>({json.dumps(driver.id)}, "
            f"Driver::Uuid{{{uuid_bytes}}}, bus_{driver.i2c_id}, 0x{driver.address:02x});"
        )
        lines.append(f"        if (driver_status_{index} != ESP_OK) return driver_status_{index};")
    lines.extend(["        return ESP_OK;", "    }();",
                  "    detail::publish_configured_drivers_status(result);", "    return result;", "}",
                  "void initialize_configured_drivers() { (void)initialize_configured_drivers_checked(); }",
                  "}  // namespace espos", ""])
    return "\n".join(lines)


def cmake_quote(path):
    return '"' + path.as_posix().replace("$", "\\$").replace(";", "\\;").replace('"', '\\"') + '"'


def cmake_source(config):
    platforms = {driver.platform for driver in config.drivers}
    sources = sorted({PLATFORMS[name].source for name in platforms})
    lines = ["# Generated by tools/python/espos_config.py.", f"set(ESPOS_PROFILE {config.profile})", "set(ESPOS_DRIVER_SOURCES"]
    lines.extend(f"    {cmake_quote(source)}" for source in sources)
    lines.append(")")
    for flag, enabled in (
        ("ESPOS_USE_SPARKFUN_GNSS", "sparkfun_gnss" in platforms),
        ("ESPOS_USE_BME680", "bme680" in platforms),
        ("ESPOS_USE_LVGL", config.lvgl_enabled),
        ("ESPOS_USE_WIFI", config.wifi_enabled),
    ):
        lines.append(f"set({flag} {'ON' if enabled else 'OFF'})")
    for key in CORE_LIBRARIES:
        lines.append(f"set(ESPOS_USE_{key.upper()} {'ON' if getattr(config, key) else 'OFF'})")
    lines.extend([
        f"set(ESPOS_USE_TRACE {'ON' if config.trace_enabled else 'OFF'})",
        f"set(ESPOS_TRACE_BUFFER_EVENTS {config.trace_buffer_events})",
        f"set(ESPOS_TRACE_STREAM {'ON' if config.trace_stream else 'OFF'})",
    ])
    lines.append(f"set(ESPOS_CONFIGURED_FAT_STORAGE {'ON' if config.fat_filesystem and config.fat_storage is not None else 'OFF'})")
    logo_file = cmake_quote(Path(config.boot_screen.logo)) if config.boot_screen.logo else '""'
    lines.append(f"set(ESPOS_BOOT_LOGO_FILE {logo_file})")
    return "\n".join(lines) + "\n"


def cpp_literal(value):
    # Emit exact UTF-8 bytes independently of the compiler's source/execution
    # codepage. Escaping every byte prevents hexadecimal-escape continuation.
    if value.isascii():
        return json.dumps(value)
    return '"' + ''.join(f"\\x{byte:02x}" for byte in value.encode("utf-8")) + '"'


def boot_screen_header(settings):
    lines = ["// Generated by tools/python/espos_config.py. Do not edit.",
             "// ESPOS_BOOT_SCREEN_CONFIGURATION v1", "#pragma once", '#include "lvgl.h"',
             f"#define ESPOS_BOOT_TITLE {cpp_literal(settings.title)}"]
    lines.extend(f"#define ESPOS_BOOT_{key.upper()}_COLOR 0x{color:06x}u" for key, color in settings.colors)
    lines.append(f"#define ESPOS_BOOT_HAS_LOGO {1 if settings.image else 0}")
    if settings.image:
        image = settings.image
        lines.extend(["", "// Straight-alpha BGRA bytes: ARGB8888 on ESP's little-endian processors.",
                      "// Flash-mapped constant pixels; no boot-time file read or PNG decode.",
                      "alignas(4) inline constexpr unsigned char espos_boot_logo_pixels[] = {"])
        for offset in range(0, len(image.bgra), 24):
            lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in image.bgra[offset:offset + 24]) + ",")
        lines.extend(["};", "inline constexpr lv_image_dsc_t espos_boot_logo = []() constexpr {",
                      "    lv_image_dsc_t image{};", "    image.header.magic = LV_IMAGE_HEADER_MAGIC;",
                      "    image.header.cf = LV_COLOR_FORMAT_ARGB8888;", "    image.header.flags = 0;",
                      f"    image.header.w = {image.width};", f"    image.header.h = {image.height};",
                      f"    image.header.stride = {image.width * 4};",
                      "    image.data_size = sizeof(espos_boot_logo_pixels);",
                      "    image.data = espos_boot_logo_pixels;", "    return image;", "}();"])
    return "\n".join(lines) + "\n"


def fat_storage_header(settings):
    return "\n".join([
        "// Generated by tools/python/espos_config.py. Do not edit.",
        "#pragma once", '#include <FatFilesystem.h>',
        "namespace espos::fat::configured {",
        f"inline constexpr char mountPath[] = {cpp_literal(settings.mount_path)};",
        f"inline constexpr char partitionLabel[] = {cpp_literal(settings.partition_label)};",
        f"inline constexpr std::uint32_t partitionSizeBytes = {settings.partition_size_kib * 1024}u;",
        "// Aspect-managed boot mounts after prerequisites; legacy apps mount before app_main.",
        "// mount() remains available for an explicit retry after a startup failure.",
        "// Explicit caller opt-in only: true may format the selected media on mount failure.",
        "// Serialize lifecycle calls and close all native files before unmount().",
        "[[nodiscard]] esp_err_t mount(bool formatIfMountFailed = false) noexcept;",
        "[[nodiscard]] esp_err_t unmount() noexcept;",
        "// Borrowed inspection only; do not change the native mount behind this helper.",
        "[[nodiscard]] const Volume& volume() noexcept;",
        "} // namespace espos::fat::configured", "",
        "// Idempotent configured-storage startup for the Aspect dependency graph.",
        'extern "C" esp_err_t espos_fat_storage_start() noexcept;',
        'extern "C" bool espos_fat_storage_ready() noexcept;',
        "// Idempotent rollback, including retained bus ownership after failed setup.",
        'extern "C" esp_err_t espos_fat_storage_stop() noexcept;',
        "// Compatibility hook for custom apps using the legacy startup wrapper.",
        'extern "C" void espos_fat_storage_startup() noexcept;', "",
    ])


def fat_storage_cpp(settings):
    lines = [
        "// Generated by tools/python/espos_config.py. Do not edit.",
        '#include "espos_fat_storage.h"',
    ]
    if settings.backend == "internal_flash":
        lines.append('#include "esp_partition.h"')
    else:
        lines.append('#include "esp_private/esp_gpio_reserve.h"')
        if settings.backend == "sdspi":
            lines.append('#include "driver/spi_master.h"')
    lines += ["", "namespace espos::fat::configured {", "namespace {", "Volume configuredVolume;"]
    if settings.backend == "sdspi":
        lines += [f"constexpr spi_host_device_t configuredBus = SPI{settings.sdspi.host}_HOST;", "bool ownsSpiBus = false;"]
    lines += ["}", "const Volume& volume() noexcept { return configuredVolume; }", "",
              "esp_err_t mount(bool formatIfMountFailed) noexcept {",
              "    if (configuredVolume.mounted()) return ESP_ERR_INVALID_STATE;",
              "    auto config = defaultMountConfig();",
              "    config.format_if_mount_failed = formatIfMountFailed;"]
    if settings.backend != "internal_flash":
        if settings.backend == "sdmmc":
            names = ("clk", "cmd", "d0") if settings.sdmmc.width == 1 else ("clk", "cmd", "d0", "d1", "d2", "d3")
            pins = [getattr(settings.sdmmc, name) for name in names]
        else:
            pins = [getattr(settings.sdspi, name) for name in ("clk", "mosi", "miso", "cs")]
        mask = sum(1 << pin for pin in pins)
        lines += [
            "    // SDK/BSP reservations include the actual active flash/PSRAM routing.",
            f"    if (esp_gpio_is_reserved(0x{mask:016x}ULL)) return ESP_ERR_INVALID_ARG;",
        ]
    if settings.backend == "internal_flash":
        lines += [
            "    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, partitionLabel);",
            "    if (!partition) return ESP_ERR_NOT_FOUND;",
            "    if (partition->size != partitionSizeBytes) return ESP_ERR_INVALID_SIZE;",
            "    return configuredVolume.mountFlash(mountPath, partitionLabel, config);",
        ]
    elif settings.backend == "sdmmc":
        mmc = settings.sdmmc
        lines += [
            "#if !SOC_SDMMC_HOST_SUPPORTED",
            '#error "The selected target does not support SDMMC; regenerate for a supported target or SDSPI."',
            "#else",
            "    sdmmc_host_t host = SDMMC_HOST_DEFAULT();",
        ]
        if mmc.slot >= 0:
            lines.append(f"    host.slot = {mmc.slot};")
        lines += [
            "    // Preserve SDK deinit/context flags while selecting the requested bus width.",
            "    host.flags &= ~(SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);",
            f"    host.flags |= SDMMC_HOST_FLAG_{mmc.width}BIT;",
            "    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();",
            f"    slot.width = {mmc.width};",
        ]
        active = ("clk", "cmd", "d0") if mmc.width == 1 else ("clk", "cmd", "d0", "d1", "d2", "d3")
        for name in ("clk", "cmd", "d0", "d1", "d2", "d3"):
            pin = getattr(mmc, name) if name in active else -1
            lines.append(f"    slot.{name} = static_cast<gpio_num_t>({pin});")
        lines += ["    return configuredVolume.mountSdmmc(mountPath, host, slot, config);", "#endif"]
    else:
        spi = settings.sdspi
        lines += [
            "    if (ownsSpiBus) return ESP_ERR_INVALID_STATE; // Previous cleanup must finish first.",
            "    spi_bus_config_t bus{};",
            "    for (auto& pin : bus.iocfg) pin = -1; // Disable every unused quad/octal signal.",
            f"    bus.mosi_io_num = {spi.mosi};",
            f"    bus.miso_io_num = {spi.miso};",
            f"    bus.sclk_io_num = {spi.clk};",
            "    bus.quadwp_io_num = -1; bus.quadhd_io_num = -1; bus.max_transfer_sz = 4096;",
            "    const auto initialized = spi_bus_initialize(configuredBus, &bus, SPI_DMA_CH_AUTO);",
            "    if (initialized != ESP_OK) return initialized; // Never claim/free an external bus.",
            "    ownsSpiBus = true;",
            "    sdmmc_host_t host = SDSPI_HOST_DEFAULT(); host.slot = configuredBus;",
            "    sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();",
            f"    device.host_id = configuredBus; device.gpio_cs = static_cast<gpio_num_t>({spi.cs});",
            "    const auto result = configuredVolume.mountSdspi(mountPath, host, device, config);",
            "    if (result != ESP_OK) {",
            "        const auto released = spi_bus_free(configuredBus);",
            "        if (released == ESP_OK) ownsSpiBus = false;",
            "    }",
            "    return result; // Preserve the mount error even if cleanup also failed.",
        ]
    lines += ["}", "", "esp_err_t unmount() noexcept {"]
    if settings.backend == "sdspi":
        lines += [
            "    if (!configuredVolume.mounted() && !ownsSpiBus) return ESP_ERR_INVALID_STATE;",
            "    const auto result = configuredVolume.mounted() ? configuredVolume.unmount() : ESP_OK;",
            "    if (!ownsSpiBus) return result;",
            "    const auto released = spi_bus_free(configuredBus);",
            "    if (released == ESP_OK) ownsSpiBus = false;",
            "    return result != ESP_OK ? result : released;",
        ]
    else:
        lines.append("    return configuredVolume.unmount();")
    lines += ["}", "} // namespace espos::fat::configured", "",
              'extern "C" esp_err_t espos_fat_storage_stop() noexcept {',
              "    namespace storage = espos::fat::configured;"]
    pending = " && !storage::ownsSpiBus" if settings.backend == "sdspi" else ""
    lines += [f"    if (!storage::volume().mounted(){pending}) return ESP_OK;",
              "    return storage::unmount();", "}", ""]
    return "\n".join(lines)


def fat_storage_cmake(settings):
    private = "esp_partition" if settings.backend == "internal_flash" else "esp_hw_support esp_driver_spi" if settings.backend == "sdspi" else "esp_hw_support"
    return ("# Generated by tools/python/espos_config.py.\n"
            'idf_component_register(SRCS "espos_fat_storage.cpp" "espos_fat_startup.cpp" INCLUDE_DIRS "."\n'
            '    REQUIRES fat_filesystem' + (f" PRIV_REQUIRES {private} log" if private else " PRIV_REQUIRES log") + "\n"
            '    WHOLE_ARCHIVE TRUE)\n'
            'target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)\n'
            '# Keep startup active for custom applications that do not reference the helper.\n'
            'target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=app_main")\n')


def fat_storage_startup_cpp():
    return "\n".join([
        "// Generated by tools/python/espos_config.py. Do not edit.",
        "// ESPOS_FAT_STORAGE_AUTOSTART v1",
        '#include "espos_fat_storage.h"',
        '#include "esp_log.h"',
        '#include "esp_err.h"', "",
        "// Called by Aspect after prerequisites or by the legacy pre-app wrapper.",
        "// Mount errors propagate to the graph; media is never formatted implicitly.",
        'extern "C" bool espos_fat_storage_ready() noexcept {',
        "    return espos::fat::configured::volume().mounted();",
        "}", "",
        'extern "C" esp_err_t espos_fat_storage_start() noexcept {',
        "    namespace storage = espos::fat::configured;",
        "    if (storage::volume().mounted()) return ESP_OK;",
        "    const auto result = storage::mount(false);",
        "    if (result == ESP_OK) {",
        '        ESP_LOGI("fat_storage", "Mounted configured FAT filesystem at %s", storage::mountPath);',
        "    } else {",
        '        ESP_LOGE("fat_storage", "Could not mount configured FAT filesystem at %s: %s (0x%x); formatting disabled",',
        "                 storage::mountPath, esp_err_to_name(result), static_cast<unsigned>(result));",
        "    }",
        "    return result;",
        "}", "",
        'extern "C" void espos_fat_storage_startup() noexcept {',
        "    (void)espos_fat_storage_start();",
        "}", "",
        'extern "C" void __real_app_main(void);',
        "#if defined(__GNUC__)",
        "#define ESPOS_FAT_WEAK __attribute__((weak))",
        "#else",
        "// Non-SDK host contract tests may use a compiler without ELF weak symbols.",
        "#define ESPOS_FAT_WEAK",
        "#endif",
        "// Firmware uses GNU weak imports. Explicit definition also permits",
        "// non-ELF application ports to opt in with a real marker function.",
        "#if defined(__GNUC__) || defined(ESPOS_ASPECT_MANAGED_STARTUP)",
        'extern "C" bool espos_startup_uses_aspect() noexcept ESPOS_FAT_WEAK;',
        "#endif",
        'extern "C" ESPOS_FAT_WEAK void __wrap_app_main(void) {',
        "#if defined(__GNUC__)",
        "    const bool managed = espos_startup_uses_aspect && espos_startup_uses_aspect();",
        "#elif defined(ESPOS_ASPECT_MANAGED_STARTUP)",
        "    const bool managed = espos_startup_uses_aspect();",
        "#else",
        "    const bool managed = false;",
        "#endif",
        "    if (!managed) espos_fat_storage_startup();",
        "    __real_app_main();",
        "}",
        "#undef ESPOS_FAT_WEAK", "",
    ])


def cmake_literal(value):
    """Bracket quoting avoids variable, escape and quote evaluation in paths."""
    delimiter = "="
    while "]" + delimiter + "]" in value:
        delimiter += "="
    return "[" + delimiter + "[" + value + "]" + delimiter + "]"


def fat_image_cmake(config):
    lines = ["# Generated by tools/python/espos_config.py. Do not edit."]
    settings = config.fat_storage
    if not config.fat_filesystem or settings is None or not settings.content_directory:
        return "\n".join(lines + ["# No host content directory selected: preserve existing device data.", ""])
    lines += [
        "# Explicit image provisioning replaces this partition on every project upload.",
        f"set(espos_fat_content_directory {cmake_literal(settings.content_directory)})",
        "if(NOT IS_DIRECTORY \"${espos_fat_content_directory}\")",
        '    message(FATAL_ERROR "The selected FAT content directory no longer exists: ${espos_fat_content_directory}")',
        "endif()",
        "# The SDK CMake image wrapper does not forward 512-byte WL mode; do not",
        "# silently create incompatible SAFE/PERF metadata. Native defaults are 4096.",
        "if(NOT CONFIG_WL_SECTOR_SIZE EQUAL 4096 OR NOT CONFIG_FATFS_SECTOR_4096)",
        '    message(FATAL_ERROR "Host FAT image provisioning requires CONFIG_WL_SECTOR_SIZE_4096 and CONFIG_FATFS_SECTOR_4096 with ESP-IDF 6.1 native image integration.")',
        "endif()",
        'file(RELATIVE_PATH espos_fat_build_relative "${espos_fat_content_directory}" "${CMAKE_BINARY_DIR}")',
        'if(NOT espos_fat_build_relative MATCHES "^[.][.](/|$)" AND NOT IS_ABSOLUTE "${espos_fat_build_relative}")',
        '    message(FATAL_ERROR "The FAT content directory must not contain the project build directory or its generated image.")',
        "endif()",
        "if(CONFIG_FATFS_LFN_NONE)",
        "    set(espos_fat_long_names 0)",
        "    set(espos_fat_max_name 12)",
        "else()",
        "    set(espos_fat_long_names 1)",
        "    set(espos_fat_max_name ${CONFIG_FATFS_MAX_LFN})",
        "endif()",
        "# Validate every build; the native SDK ALL target regenerates changed,",
        "# added and removed files without copying the source tree into this project.",
        "add_custom_target(espos_fat_content_validate",
        f'    COMMAND "${{PYTHON}}" {cmake_literal(Path(__file__).resolve().as_posix())}',
        '        validate-fat-content "${espos_fat_content_directory}"',
        '        --long-filenames "${espos_fat_long_names}" --max-name "${espos_fat_max_name}"',
        f'        --partition-size {settings.partition_size_kib * 1024}',
        "    VERBATIM)",
        f'fatfs_create_spiflash_image({settings.partition_label} "${{espos_fat_content_directory}}" FLASH_IN_PROJECT)',
        f"add_dependencies(fatfs_{settings.partition_label}_bin espos_fat_content_validate)",
        "",
    ]
    return "\n".join(lines)


def generate(config, output_dir):
    outputs = {
        "espos_config.cpp": cpp_source(config),
        "espos_components.cmake": cmake_source(config),
        "espos_fat_image.cmake": fat_image_cmake(config),
    }
    if config.lvgl_enabled:
        outputs["espos_boot_screen.h"] = boot_screen_header(config.boot_screen)
    storage_files = ("espos_fat_storage.h", "espos_fat_storage.cpp", "espos_fat_startup.cpp", "CMakeLists.txt")
    if config.fat_filesystem and config.fat_storage is not None:
        settings = config.fat_storage
        # Install the helper before publishing the CMake flag that selects it.
        outputs = {
            "espos_fat_storage/espos_fat_storage.h": fat_storage_header(settings),
            "espos_fat_storage/espos_fat_storage.cpp": fat_storage_cpp(settings),
            "espos_fat_storage/espos_fat_startup.cpp": fat_storage_startup_cpp(),
            "espos_fat_storage/CMakeLists.txt": fat_storage_cmake(settings),
            **outputs,
        }
        if settings.content_directory:
            outputs["espos_fat_image.json"] = json.dumps({
                "partition_label": settings.partition_label,
                "content_directory": settings.content_directory,
                "partition_size_bytes": settings.partition_size_kib * 1024,
            }, ensure_ascii=False, indent=2) + "\n"
    output_dir.mkdir(parents=True, exist_ok=True)
    for name, contents in outputs.items():
        destination = output_dir / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        encoded = contents.encode("utf-8")
        if destination.is_file() and destination.read_bytes() == encoded:
            continue
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(dir=destination.parent, prefix=f".{destination.name}.", delete=False) as target:
                temporary = Path(target.name)
                target.write(encoded)
            os.replace(temporary, destination)
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
    if not config.fat_filesystem or config.fat_storage is None:
        # These are fixed generated files, not a recursive deletion of a user
        # directory. Unexpected user files remain untouched and unregistered.
        for name in storage_files:
            (output_dir / "espos_fat_storage" / name).unlink(missing_ok=True)
        try:
            (output_dir / "espos_fat_storage").rmdir()
        except (FileNotFoundError, OSError):
            pass
    if not config.fat_filesystem or config.fat_storage is None or not config.fat_storage.content_directory:
        (output_dir / "espos_fat_image.json").unlink(missing_ok=True)
    if not config.lvgl_enabled:
        (output_dir / "espos_boot_screen.h").unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    validate_command = commands.add_parser("validate", help="validate a YAML configuration")
    validate_command.add_argument("config", type=Path)
    validate_command.add_argument("--target", default="esp32s3", help="ESP-IDF target used to validate storage GPIO capabilities")
    generate_command = commands.add_parser("generate", help="generate ESP-IDF startup and build files")
    generate_command.add_argument("config", type=Path)
    generate_command.add_argument("--output-dir", type=Path, required=True)
    generate_command.add_argument("--target", default="esp32s3", help="ESP-IDF target used to validate storage GPIO capabilities")
    content_command = commands.add_parser("validate-fat-content", help="validate current host files before native FAT image generation")
    content_command.add_argument("directory", type=Path)
    content_command.add_argument("--long-filenames", type=int, choices=(0, 1), default=1)
    content_command.add_argument("--max-name", type=int, default=255)
    content_command.add_argument("--partition-size", type=int, help="reject source bytes larger than the selected partition before native image generation")
    args = parser.parse_args()
    try:
        if args.command == "validate-fat-content":
            if not 1 <= args.max_name <= 255:
                raise ConfigError("FAT maximum filename length must be from 1 to 255")
            if args.partition_size is not None and (not 65536 <= args.partition_size <= 16777216 or args.partition_size % 4096):
                raise ConfigError("FAT partition size must be 64 KiB to 16 MiB in multiples of 4096 bytes")
            validate_fat_content_directory(args.directory.absolute(), bool(args.long_filenames), args.max_name, args.partition_size)
            print("Validated FAT host content directory")
            return 0
        config = load_configuration(args.config, args.target)
        if args.command == "generate":
            generate(config, args.output_dir)
        print(f"Validated {config.name}: {len(config.buses)} I2C bus(es), {len(config.drivers)} driver(s)")
    except (ConfigError, yaml.YAMLError, OSError) as error:
        print(f"Configuration error: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

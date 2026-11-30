#!/usr/bin/env python3
"""Validate ESPOS YAML and generate its native ESP-IDF startup code."""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field, replace
from service_config import ServiceSettings, ServiceError, LIBRARIES as SERVICE_LIBRARIES, parse as parse_services, header as services_header, outputs as service_outputs
import json
import ipaddress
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
class SntpSettings:
    enabled: bool = False
    server: str = "pool.ntp.org"
    sync_on_startup: bool = True
    daily_sync: bool = True
    timeout_ms: int = 15000


@dataclass(frozen=True)
class DdnsSettings:
    enabled: bool = False
    server: str = ""
    port: int = 53
    zone: str = ""
    hostname: str = ""
    ttl_seconds: int = 300
    refresh_seconds: int = 300
    timeout_ms: int = 3000
    protocol: str = "tcp"
    allow_unsigned_updates: bool = False


@dataclass(frozen=True)
class UpnpSettings:
    enabled: bool = False
    device_name: str = "ESP-OS"
    http_port: int = 8080
    max_age_seconds: int = 1800


@dataclass(frozen=True)
class MqttSettings:
    enabled: bool = False
    broker: str = ""
    port: int = 8883
    client_id: str = ""
    username: str = ""
    password_file: str = ""
    tls: bool = True
    sync_time: bool = True
    ca_certificate: str = ""
    tls_server_name: str = ""
    allow_plaintext_credentials: bool = False
    keepalive_seconds: int = 60
    connect_timeout_ms: int = 5000
    retry_seconds: int = 5
    poll_interval_ms: int = 20
    password: str = field(default="", repr=False)
    ca_pem: str = field(default="", repr=False)


LVGL_BOARDS = ("automatic", "custom", "crowpanel_p4", "crowpanel_advance_7_s3")
LVGL_BOARD_IDS = {"custom": 1, "crowpanel_p4": 2, "crowpanel_advance_7_s3": 3}
LVGL_PSRAM_MODES = ("automatic", "quad", "octal")
# SOC_SPIRAM_SUPPORTED in the supported ESP-IDF 6.1 baseline. Module presence,
# bus mode and wiring remain the selected BSP/SDK configuration's responsibility.
LVGL_PSRAM_TARGETS = frozenset(("esp32", "esp32s2", "esp32s3", "esp32p4",
                                "esp32c5", "esp32c61", "esp32s31", "esp32h4"))
# RGB data/control, the native touch/controller bus and its wake signal.
CROWPANEL_ADVANCE_7_PINS = frozenset((
    21, 47, 48, 45, 38, 9, 10, 11, 12, 13, 14, 7, 17, 18, 3, 46,
    42, 41, 40, 39, 15, 16, 1,
))


@dataclass(frozen=True)
class LvglSettings:
    board: str = "automatic"
    width: int = 1024
    height: int = 600
    rotation: int = 0
    buffer_lines: int = 16
    double_buffer: bool = False
    draw_buffers_in_psram: bool = False
    psram_mode: str = "automatic"

    def resolved_board(self, target):
        return ("crowpanel_p4" if target == "esp32p4" else "custom") if self.board == "automatic" else self.board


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
    sntp: bool = False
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
    esphome_api: bool = False
    ddns: bool = False
    upnp: bool = False
    mqtt: bool = False
    mqtt_agent: bool = False
    ota_manager: bool = False
    runtime_settings: bool = False
    diagnostics: bool = False
    app_state: bool = False
    mdns_service: bool = False
    http_service: bool = False
    mqtt_outbox: bool = False
    fat_filesystem: bool = False
    trace_enabled: bool = False
    trace_buffer_events: int = 1024
    trace_stream: bool = False
    fat_storage: FatStorage | None = None
    target: str = "esp32s3"
    boot_screen: BootScreen = BootScreen()
    sntp_settings: SntpSettings = SntpSettings()
    ddns_settings: DdnsSettings = DdnsSettings()
    upnp_settings: UpnpSettings = UpnpSettings()
    mqtt_settings: MqttSettings = MqttSettings()
    services: ServiceSettings = field(default_factory=ServiceSettings)
    lvgl_settings: LvglSettings = LvglSettings()


# ESPOS_OPTIONAL_CORE_LIBRARIES v1
# ESPOS_APPLICATION_LIBRARIES v1
# ESPOS_COAP_LIBRARY v1
# ESPOS_DDS_LIBRARY v1
# ESPOS_LWM2M_LIBRARY v1
# ESPOS_WEBSOCKET_LIBRARY v1
# ESPOS_ESPHOME_API_LIBRARY v1
# ESPOS_DDNS_LIBRARY v1
# ESPOS_UPNP_LIBRARY v1
# ESPOS_NETWORK_SERVICES_CONFIGURATION v1
# ESPOS_MQTT_LIBRARY v1
# ESPOS_MQTT_CONFIGURATION v1
# ESPOS_OPTIONAL_SERVICES v1
# ESPOS_FAT_FILESYSTEM_LIBRARY v1
# ESPOS_FAT_STORAGE_CONFIGURATION v1
# ESPOS_FAT_STORAGE_AUTOSTART v1
# ESPOS_FAT_CONTENT_IMAGE v1
CORE_LIBRARIES = ("core_mqtt", "core_mqtt_agent", "core_sntp", "core_json", "core_pkcs11",
                  "task_scheduler", "grasp", "vault", "amqp", "coap", "dds", "lwm2m", "websocket", "esphome_api", "ddns", "upnp", "mqtt", "mqtt_agent", "fat_filesystem", "sntp", *SERVICE_LIBRARIES)
LIBRARY_DEFAULTS = {"grasp": True}
# ESPOS_TRACE_CONFIGURATION v1
# ESPOS_BOOT_SCREEN_CONFIGURATION v1
# ESPOS_LVGL_CONFIGURATION v1
# ESPOS_SNTP_CONFIGURATION v1
# Match Project Creator's Wi-Fi-capable target policy, including the CrowPanel
# P4's separately required external-radio/backend integration.
SNTP_WIFI_TARGETS = {"esp32", "esp32s2", "esp32s3", "esp32c2", "esp32c3", "esp32c5",
                     "esp32c6", "esp32c61", "esp32s31", "esp32p4"}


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
    document = mapping(document, "configuration", {"espos", "i2c", "drivers", "lvgl", "wifi", "libraries", "trace", "fat_filesystem", "boot_screen", "sntp", "ddns", "upnp", "mqtt", "services"}, {"espos"})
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
    sntp = sntp_settings(document.get("sntp", {}))
    ddns = ddns_settings(document.get("ddns", {}))
    upnp = upnp_settings(document.get("upnp", {}))
    mqtt = mqtt_settings(document.get("mqtt", {}), base_directory or Path.cwd())
    try:
        services = parse_services(document.get("services", {}), base_directory or Path.cwd())
    except ServiceError as error:
        raise ConfigError(str(error)) from None
    for component in SERVICE_LIBRARIES:
        libraries[component] |= services.enabled(component)
    for component in ("mdns_service", "http_service", "mqtt_outbox", "ota_manager"):
        if services.enabled(component) and (not wifi_enabled or target not in SNTP_WIFI_TARGETS):
            raise ConfigError(f"services.{component}.enabled requires Wi-Fi on a supported target")
    libraries["mqtt_agent"] |= libraries["mqtt_outbox"]
    if (mqtt.enabled and mqtt.tls and mqtt.sync_time) or services.enabled("ota_manager"):
        sntp = replace(sntp, enabled=True, sync_on_startup=True)
    libraries["ddns"] |= ddns.enabled
    libraries["upnp"] |= upnp.enabled
    libraries["mqtt_agent"] |= mqtt.enabled
    for service, settings in (("ddns", ddns), ("upnp", upnp), ("mqtt", mqtt)):
        if settings.enabled and not wifi_enabled:
            raise ConfigError(f"{service}.enabled requires wifi.enabled; disable automatic startup for library-only mode")
        if settings.enabled and target not in SNTP_WIFI_TARGETS:
            raise ConfigError(f"{service}.enabled requires a Wi-Fi-capable target, not {target}")
    libraries["sntp"] |= sntp.enabled
    if sntp.enabled:
        if not sntp.sync_on_startup and not sntp.daily_sync:
            raise ConfigError("sntp.enabled requires sync_on_startup or daily_sync; use enabled: false for library-only mode")
        if not wifi_enabled:
            raise ConfigError("sntp.enabled requires wifi.enabled; use library-only mode for an application-owned Ethernet interface")
        if target not in SNTP_WIFI_TARGETS:
            raise ConfigError(f"sntp.enabled requires a Wi-Fi-capable target, not {target}")
    # MQTT Agent wraps the coreMQTT state machine; it always needs that library.
    libraries["core_mqtt"] |= libraries["core_mqtt_agent"]
    # Keep legacy core selections usable while new ESP-OS APIs are independently
    # selected. New MQTT libraries never implicitly turn on the old GUI options.
    libraries["mqtt"] |= libraries["mqtt_agent"]
    # Full-profile keyboard/trie startup requires the named-task wrapper.
    # The independent boot cron service remains built in for both profiles.
    libraries["task_scheduler"] |= profile == "full" or libraries["sntp"] or libraries["mqtt_agent"]
    # These libraries own dynamic storage through Grasp, even when its own
    # checkbox was explicitly cleared before selecting a dependent library.
    libraries["grasp"] |= libraries["vault"] or libraries["amqp"] or libraries["coap"] or libraries["dds"] or libraries["lwm2m"] or libraries["websocket"] or libraries["esphome_api"] or libraries["upnp"] or libraries["sntp"] or libraries["mqtt"] or libraries["mqtt_agent"]
    libraries["grasp"] |= any(libraries[name] for name in SERVICE_LIBRARIES)

    trace = mapping(document.get("trace", {}), "trace", {"enabled", "buffer_events", "stream"})
    trace_enabled = trace.get("enabled", False)
    trace_stream = trace.get("stream", False)
    for key, value in (("enabled", trace_enabled), ("stream", trace_stream)):
        if type(value) is not bool:
            raise ConfigError(f"trace.{key} must be true or false")
    trace_buffer_events = integer(trace.get("buffer_events", 1024), "trace.buffer_events", 128, 4096)

    lvgl = mapping(document.get("lvgl", {}), "lvgl", {
        "enabled", "board", "width", "height", "rotation", "buffer_lines", "double_buffer", "draw_buffers_in_psram", "psram_mode"})
    lvgl_enabled = lvgl.get("enabled", False)
    if type(lvgl_enabled) is not bool:
        raise ConfigError("lvgl.enabled must be true or false")
    display = lvgl_settings(lvgl, target, lvgl_enabled)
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
    uses_crowpanel_7 = lvgl_enabled and display.resolved_board(target) == "crowpanel_advance_7_s3"
    used_pins = ({pin: "lvgl.board (CrowPanel Advance 7 display/touch)" for pin in CROWPANEL_ADVANCE_7_PINS}
                 if uses_crowpanel_7 else {})
    if len(bus_entries) > 2:
        raise ConfigError("i2c supports at most two buses on ESP32-S3")
    if uses_crowpanel_7 and len(bus_entries) > 1:
        raise ConfigError("lvgl.board reserves I2C0 for CrowPanel Advance 7 touch/backlight; i2c supports at most one additional bus")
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
    if services.enabled("mqtt_outbox"):
        directory = services.values["mqtt_outbox"]["directory"]
        if not mqtt.enabled or not fat_storage or not libraries["fat_filesystem"] or not directory.startswith(fat_storage.mount_path.rstrip("/")+"/"):
            raise ConfigError("Automatic MQTT outbox requires configured MQTT Agent and a directory inside the configured FAT mount; use library-only mode for application-owned storage")
        if fat_storage.backend == "internal_flash" and services.values["mqtt_outbox"]["max_bytes"]>fat_storage.partition_size_kib*1024//2:
            raise ConfigError("Automatic MQTT outbox must use at most half of the configured FAT partition for journals")
    if services.enabled("http_service") and upnp.enabled and services.values["http_service"]["port"]==upnp.http_port:
        raise ConfigError("HTTP admin and UPnP description services require different ports")
    return Configuration(name, tuple(buses), tuple(drivers), lvgl_enabled=lvgl_enabled,
                         profile=profile, wifi_enabled=wifi_enabled, **libraries,
                         trace_enabled=trace_enabled, trace_buffer_events=trace_buffer_events,
                         trace_stream=trace_enabled and trace_stream,
                         fat_storage=fat_storage, target=target, boot_screen=boot_screen,
                         sntp_settings=sntp, ddns_settings=ddns, upnp_settings=upnp, mqtt_settings=mqtt, services=services, lvgl_settings=display)


def load_configuration(path, target="esp32s3"):
    with path.open("r", encoding="utf-8") as source:
        return validate(yaml.load(source, Loader=UniqueKeyLoader), target, path.resolve().parent)


def lvgl_settings(value, target="esp32s3", enabled=False):
    """Validate physical display geometry separately from LVGL's logical rotation."""
    value = mapping(value, "lvgl", {
        "enabled", "board", "width", "height", "rotation", "buffer_lines", "double_buffer", "draw_buffers_in_psram", "psram_mode"})
    board = value.get("board", "automatic")
    if not isinstance(board, str) or board not in LVGL_BOARDS:
        raise ConfigError("lvgl.board must be one of " + ", ".join(LVGL_BOARDS))
    preset_7 = board == "crowpanel_advance_7_s3"
    width = integer(value.get("width", 800 if preset_7 else 1024), "lvgl.width", 64, 4096)
    height = integer(value.get("height", 480 if preset_7 else 600), "lvgl.height", 64, 4096)
    rotation = integer(value.get("rotation", 0), "lvgl.rotation", 0, 270)
    if rotation not in (0, 90, 180, 270):
        raise ConfigError("lvgl.rotation must be 0, 90, 180 or 270 degrees")
    lines = integer(value.get("buffer_lines", 40 if preset_7 else 16), "lvgl.buffer_lines", 1, 128)
    if lines > height:
        raise ConfigError("lvgl.buffer_lines must not exceed lvgl.height")
    double_buffer = value.get("double_buffer", preset_7)
    if type(double_buffer) is not bool:
        raise ConfigError("lvgl.double_buffer must be true or false")
    psram = value.get("draw_buffers_in_psram", False)
    if type(psram) is not bool:
        raise ConfigError("lvgl.draw_buffers_in_psram must be true or false")
    psram_mode = value.get("psram_mode", "automatic")
    if not isinstance(psram_mode, str) or psram_mode not in LVGL_PSRAM_MODES:
        raise ConfigError("lvgl.psram_mode must be one of " + ", ".join(LVGL_PSRAM_MODES))
    settings = LvglSettings(board, width, height, rotation, lines, double_buffer, psram, psram_mode)
    effective = settings.resolved_board(target)
    if enabled:
        if psram and target not in LVGL_PSRAM_TARGETS:
            raise ConfigError(f"lvgl.draw_buffers_in_psram requires a processor with PSRAM support; {target} does not support PSRAM")
        if psram and psram_mode != "automatic" and (target != "esp32s3" or effective != "custom"):
            raise ConfigError("lvgl.psram_mode quad/octal requires ESP32-S3 with a custom display; board presets select their own PSRAM mode")
        if effective == "crowpanel_p4" and (target != "esp32p4" or (width, height) != (1024, 600)):
            raise ConfigError("lvgl.board crowpanel_p4 requires esp32p4 and physical resolution 1024x600")
        if effective == "crowpanel_advance_7_s3" and (target != "esp32s3" or (width, height) != (800, 480)):
            raise ConfigError("lvgl.board crowpanel_advance_7_s3 requires esp32s3 and physical resolution 800x480")
    return settings


def dns_hostname(value, path, required=False):
    if not isinstance(value, str) or (not value and required):
        raise ConfigError(f"{path} must be an ASCII DNS hostname")
    if not value:
        return value
    plain = value[:-1] if value.endswith(".") else value
    if not plain or len(plain) > 253 or not plain.isascii() or not all(
            re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?", label)
            for label in plain.split(".")):
        raise ConfigError(f"{path} must be an ASCII DNS hostname of at most 253 characters with labels of at most 63 characters")
    return value


def ddns_settings(value):
    value = mapping(value, "ddns", {"enabled", "server", "port", "zone", "hostname", "ttl_seconds",
                                   "refresh_seconds", "timeout_ms", "protocol", "allow_unsigned_updates"})
    enabled = value.get("enabled", False)
    unsigned = value.get("allow_unsigned_updates", False)
    for name, flag in (("enabled", enabled), ("allow_unsigned_updates", unsigned)):
        if type(flag) is not bool:
            raise ConfigError(f"ddns.{name} must be true or false")
    server = value.get("server", "")
    if not isinstance(server, str) or (enabled and not server):
        raise ConfigError("ddns.server must be a numeric unicast DNS server IP address")
    if server:
        try:
            if "%" in server:
                raise ValueError
            address = ipaddress.ip_address(server)
            mapped = address.ipv4_mapped if address.version == 6 else None
            if address.is_unspecified or address.is_multicast or (
                    address.version == 4 and (address.packed[0] == 0 or address.packed[0] >= 224)) or (
                    address.version == 6 and address.is_link_local) or (
                    mapped is not None and (mapped.packed[0] == 0 or mapped.packed[0] >= 224)):
                raise ValueError
        except ValueError as error:
            raise ConfigError("ddns.server must be a numeric unicast IPv4 or unscoped IPv6 address; IPv6 link-local servers require a manual client scope ID") from error
    zone = dns_hostname(value.get("zone", ""), "ddns.zone", enabled)
    hostname = dns_hostname(value.get("hostname", ""), "ddns.hostname", enabled)
    if zone and hostname:
        normalized_zone, normalized_host = zone.rstrip(".").lower(), hostname.rstrip(".").lower()
        if normalized_host != normalized_zone and not normalized_host.endswith("." + normalized_zone):
            raise ConfigError("ddns.hostname must be inside ddns.zone")
    protocol = value.get("protocol", "tcp")
    if not isinstance(protocol, str) or protocol not in ("tcp", "udp"):
        raise ConfigError("ddns.protocol must be 'tcp' or 'udp'")
    if enabled and not unsigned:
        raise ConfigError("ddns.enabled requires explicit allow_unsigned_updates: true for a trusted network; this client has no TSIG authentication")
    return DdnsSettings(enabled=enabled, server=server, zone=zone, hostname=hostname,
        port=integer(value.get("port", 53), "ddns.port", 1, 65535),
        ttl_seconds=integer(value.get("ttl_seconds", 300), "ddns.ttl_seconds", 0, 2147483647),
        refresh_seconds=integer(value.get("refresh_seconds", 300), "ddns.refresh_seconds", 30, 86400),
        timeout_ms=integer(value.get("timeout_ms", 3000), "ddns.timeout_ms", 1, 120000),
        protocol=protocol, allow_unsigned_updates=unsigned)


def upnp_settings(value):
    value = mapping(value, "upnp", {"enabled", "device_name", "http_port", "max_age_seconds"})
    enabled = value.get("enabled", False)
    if type(enabled) is not bool:
        raise ConfigError("upnp.enabled must be true or false")
    name = value.get("device_name", "ESP-OS")
    try:
        valid = isinstance(name, str) and bool(name) and name == name.strip(" \t\n\r\v\f") and len(name.encode("utf-8")) <= 128 and not any(
            ord(character) < 32 or 127 <= ord(character) <= 159 or ord(character) in (0xfffe, 0xffff)
            for character in name)
    except UnicodeError:
        valid = False
    if not valid:
        raise ConfigError("upnp.device_name must be nonempty UTF-8 text of at most 128 bytes without control characters")
    return UpnpSettings(enabled=enabled, device_name=name,
        http_port=integer(value.get("http_port", 8080), "upnp.http_port", 1, 65535),
        max_age_seconds=integer(value.get("max_age_seconds", 1800), "upnp.max_age_seconds", 1800, 86400))


def mqtt_text(value, path, maximum, allow_empty=True):
    try:
        valid = isinstance(value, str) and (bool(value) or allow_empty) and len(value.encode("utf-8")) <= maximum and not any(
            ord(c) < 32 or 127 <= ord(c) <= 159 or 0xfdd0 <= ord(c) <= 0xfdef or (ord(c) & 0xffff) in (0xfffe, 0xffff) for c in value)
    except UnicodeError:
        valid = False
    if not valid:
        raise ConfigError(f"{path} must be valid MQTT UTF-8 text of at most {maximum} bytes without control characters")
    return value


def mqtt_broker(value, path, required=False):
    if not isinstance(value, str) or (required and not value):
        raise ConfigError(f"{path} must be a DNS hostname or numeric unicast IP address")
    if not value:
        return value
    try:
        if "%" in value:
            raise ValueError
        address = ipaddress.ip_address(value)
    except ValueError:
        if ":" in value or "%" in value or re.fullmatch(r"[0-9.]+", value):
            raise ConfigError(f"{path} must be a DNS hostname or numeric unicast IP address without a URL, port or IPv6 scope") from None
        return dns_hostname(value, path, required)
    mapped = address.ipv4_mapped if address.version == 6 else None
    if address.is_unspecified or address.is_multicast or (address.version == 4 and (
            address.packed[0] == 0 or address.packed[0] >= 224)) or (
            address.version == 6 and address.is_link_local) or (mapped is not None and (
            mapped.packed[0] == 0 or mapped.packed[0] >= 224)):
        raise ConfigError(f"{path} must be a unicast IP address; scoped IPv6 requires a manual transport")
    return value


def mqtt_input_path(value, path, base_directory):
    if not isinstance(value, str) or any(ord(c) < 32 or ord(c) == 127 for c in value):
        raise ConfigError(f"{path} must be a file path or an empty string")
    candidate = Path(value)
    return candidate if candidate.is_absolute() else Path(base_directory) / candidate


def mqtt_read_input(path, label, maximum):
    try:
        path = path.resolve(strict=True)
        if not path.is_file():
            raise ValueError
        with path.open("rb") as stream:
            data = stream.read(maximum + 1)
    except (OSError, ValueError):
        raise ConfigError(f"{label} must refer to a readable regular file") from None
    if len(data) > maximum:
        raise ConfigError(f"{label} must contain at most {maximum} bytes")
    return path, data


def mqtt_settings(value, base_directory):
    value = mapping(value, "mqtt", {"enabled", "broker", "port", "client_id", "username", "password_file", "tls", "sync_time",
                                   "ca_certificate", "tls_server_name", "allow_plaintext_credentials", "keepalive_seconds",
                                   "connect_timeout_ms", "retry_seconds", "poll_interval_ms"})
    enabled, tls = value.get("enabled", False), value.get("tls", True)
    plaintext = value.get("allow_plaintext_credentials", False)
    sync_time = value.get("sync_time", True)
    for name, flag in (("enabled", enabled), ("tls", tls), ("sync_time", sync_time), ("allow_plaintext_credentials", plaintext)):
        if type(flag) is not bool:
            raise ConfigError(f"mqtt.{name} must be true or false")
    broker = mqtt_broker(value.get("broker", ""), "mqtt.broker", enabled)
    server_name = mqtt_broker(value.get("tls_server_name", ""), "mqtt.tls_server_name")
    client_id = mqtt_text(value.get("client_id", ""), "mqtt.client_id", 128)
    username = mqtt_text(value.get("username", ""), "mqtt.username", 128)
    password_file, certificate = value.get("password_file", ""), value.get("ca_certificate", "")
    password_path = mqtt_input_path(password_file, "mqtt.password_file", base_directory)
    ca_path = mqtt_input_path(certificate, "mqtt.ca_certificate", base_directory)
    password = ca_pem = ""
    if enabled and password_file:
        password_path, data = mqtt_read_input(password_path, "mqtt.password_file", 1024)
        try:
            password = data.decode("utf-8")
        except UnicodeError:
            raise ConfigError("mqtt.password_file must contain raw UTF-8 text") from None
        if any(c in password for c in ("\0", "\r", "\n")):
            raise ConfigError("mqtt.password_file must not contain NUL or line-ending bytes")
        if password and not username:
            raise ConfigError("MQTT password authentication requires mqtt.username")
        password_file = password_path.as_posix()
    if enabled and tls:
        if not certificate:
            raise ConfigError("mqtt.ca_certificate is required for verified TLS")
        ca_path, data = mqtt_read_input(ca_path, "mqtt.ca_certificate", 16384)
        try:
            ca_pem = data.decode("ascii")
        except UnicodeError:
            raise ConfigError("mqtt.ca_certificate must contain ASCII PEM certificates") from None
        begin, end = ca_pem.find("-----BEGIN CERTIFICATE-----"), ca_pem.find("-----END CERTIFICATE-----")
        if "\0" in ca_pem or begin < 0 or end <= begin or "PRIVATE KEY" in ca_pem:
            raise ConfigError("mqtt.ca_certificate must contain PEM certificate blocks")
        certificate = ca_path.as_posix()
    if enabled and not tls and (username or password) and not plaintext:
        raise ConfigError("MQTT credentials over plaintext require explicit mqtt.allow_plaintext_credentials: true")
    return MqttSettings(enabled=enabled, broker=broker, port=integer(value.get("port", 8883 if tls else 1883), "mqtt.port", 1, 65535),
        client_id=client_id, username=username, password_file=password_file, tls=tls, sync_time=sync_time, ca_certificate=certificate,
        tls_server_name=server_name, allow_plaintext_credentials=plaintext,
        keepalive_seconds=integer(value.get("keepalive_seconds", 60), "mqtt.keepalive_seconds", 1, 65535),
        connect_timeout_ms=integer(value.get("connect_timeout_ms", 5000), "mqtt.connect_timeout_ms", 1, 120000),
        retry_seconds=integer(value.get("retry_seconds", 5), "mqtt.retry_seconds", 1, 3600),
        poll_interval_ms=integer(value.get("poll_interval_ms", 20), "mqtt.poll_interval_ms", 1, 1000),
        password=password, ca_pem=ca_pem)


def sntp_settings(value):
    value = mapping(value, "sntp", {"enabled", "server", "sync_on_startup", "daily_sync", "timeout_ms"})
    flags = {}
    for key, default in (("enabled", False), ("sync_on_startup", True), ("daily_sync", True)):
        flags[key] = value.get(key, default)
        if type(flags[key]) is not bool:
            raise ConfigError(f"sntp.{key} must be true or false")
    server = value.get("server", "pool.ntp.org")
    valid = isinstance(server, str) and 1 <= len(server) <= 253 and server.isascii()
    if valid and re.fullmatch(r"[0-9.]+", server):
        parts = server.split(".")
        valid = len(parts) == 4 and all(part.isdigit() and (part == "0" or not part.startswith("0"))
                                        and len(part) <= 3 and int(part) <= 255 for part in parts)
    elif valid:
        hostname = server[:-1] if server.endswith(".") else server
        valid = all(re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?", label)
                    for label in hostname.split("."))
    if not valid:
        raise ConfigError("sntp.server must be an ASCII DNS hostname or IPv4 address of at most 253 characters, without URLs or whitespace")
    return SntpSettings(server=server, timeout_ms=integer(value.get("timeout_ms", 15000), "sntp.timeout_ms", 1000, 120000), **flags)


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
    lines.append(f"set(ESPOS_LVGL_BOARD {config.lvgl_settings.resolved_board(config.target)})")
    lines.append(f"set(ESPOS_LVGL_PSRAM_MODE {config.lvgl_settings.psram_mode})")
    for flag, enabled in (
        ("ESPOS_USE_SPARKFUN_GNSS", "sparkfun_gnss" in platforms),
        ("ESPOS_USE_BME680", "bme680" in platforms),
        ("ESPOS_USE_LVGL", config.lvgl_enabled),
        ("ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM", config.lvgl_enabled and config.lvgl_settings.draw_buffers_in_psram),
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
    lines.append(f"set(ESPOS_CONFIGURED_SNTP {'ON' if config.sntp and config.sntp_settings.enabled else 'OFF'})")
    lines.append(f"set(ESPOS_CONFIGURED_NETWORK_SERVICES {'ON' if config.ddns_settings.enabled or config.upnp_settings.enabled else 'OFF'})")
    lines.append(f"set(ESPOS_CONFIGURED_MQTT {'ON' if config.mqtt_settings.enabled else 'OFF'})")
    lines.append(f"set(ESPOS_CONFIGURED_OPTIONAL_SERVICES {'ON' if config.services.any_enabled else 'OFF'})")
    lines.append("set(ESPOS_SERVICE_CONFIG_FILES")
    for file in config.services.inputs:
        lines.append(f"    {cmake_quote(Path(file))}")
    lines.append(")")
    lines.append("set(ESPOS_MQTT_CONFIG_FILES")
    if config.mqtt_settings.enabled:
        for file in (config.mqtt_settings.password_file, config.mqtt_settings.ca_certificate if config.mqtt_settings.tls else ""):
            if file:
                lines.append(f"    {cmake_quote(Path(file))}")
    lines.append(")")
    logo_file = cmake_quote(Path(config.boot_screen.logo)) if config.boot_screen.logo else '""'
    lines.append(f"set(ESPOS_BOOT_LOGO_FILE {logo_file})")
    return "\n".join(lines) + "\n"


def cpp_literal(value):
    # Emit exact UTF-8 bytes independently of the compiler's source/execution
    # codepage. Escaping every byte prevents hexadecimal-escape continuation.
    if value.isascii() and all(32 <= ord(c) < 127 for c in value):
        return json.dumps(value)
    return '"' + ''.join(f"\\x{byte:02x}" for byte in value.encode("utf-8")) + '"'


def network_services_config_header(ddns, upnp):
    return "\n".join([
        "// Generated by tools/python/espos_config.py. Do not edit.",
        "// ESPOS_NETWORK_SERVICES_CONFIGURATION v1", "#pragma once",
        f"#define ESPOS_DDNS_ENABLED {1 if ddns.enabled else 0}",
        f"#define ESPOS_DDNS_SERVER {cpp_literal(ddns.server)}",
        f"#define ESPOS_DDNS_PORT {ddns.port}u",
        f"#define ESPOS_DDNS_ZONE {cpp_literal(ddns.zone)}",
        f"#define ESPOS_DDNS_HOSTNAME {cpp_literal(ddns.hostname)}",
        f"#define ESPOS_DDNS_TTL_SECONDS {ddns.ttl_seconds}u",
        f"#define ESPOS_DDNS_REFRESH_SECONDS {ddns.refresh_seconds}u",
        f"#define ESPOS_DDNS_TIMEOUT_MS {ddns.timeout_ms}u",
        f"#define ESPOS_DDNS_PROTOCOL {1 if ddns.protocol == 'tcp' else 0}",
        f"#define ESPOS_DDNS_ALLOW_UNSIGNED_UPDATES {str(ddns.allow_unsigned_updates).lower()}",
        f"#define ESPOS_UPNP_ENABLED {1 if upnp.enabled else 0}",
        f"#define ESPOS_UPNP_DEVICE_NAME {cpp_literal(upnp.device_name)}",
        f"#define ESPOS_UPNP_HTTP_PORT {upnp.http_port}u",
        f"#define ESPOS_UPNP_MAX_AGE_SECONDS {upnp.max_age_seconds}u", "",
    ])


def mqtt_config_header(settings):
    server_name = settings.tls_server_name or settings.broker
    return "\n".join([
        "// Generated from project-local MQTT configuration. Do not commit this file.",
        "// ESPOS_MQTT_CONFIGURATION v1", "#pragma once",
        f"#define ESPOS_MQTT_ENABLED {int(settings.enabled)}",
        f"#define ESPOS_MQTT_BROKER {cpp_literal(settings.broker.rstrip('.'))}",
        "#define ESPOS_MQTT_HOST ESPOS_MQTT_BROKER",
        f"#define ESPOS_MQTT_PORT {settings.port}u",
        f"#define ESPOS_MQTT_CLIENT_ID {cpp_literal(settings.client_id)}",
        f"#define ESPOS_MQTT_USERNAME {cpp_literal(settings.username)}",
        f"#define ESPOS_MQTT_PASSWORD {cpp_literal(settings.password)}",
        f"#define ESPOS_MQTT_TLS {int(settings.tls)}",
        f"#define ESPOS_MQTT_SYNC_TIME {int(settings.sync_time)}",
        f"#define ESPOS_MQTT_SERVER_NAME {cpp_literal(server_name.rstrip('.'))}",
        f"#define ESPOS_MQTT_CA_PEM {cpp_literal(settings.ca_pem)}",
        f"#define ESPOS_MQTT_ALLOW_PLAINTEXT_CREDENTIALS {str(settings.allow_plaintext_credentials).lower()}",
        f"#define ESPOS_MQTT_KEEPALIVE_SECONDS {settings.keepalive_seconds}u",
        f"#define ESPOS_MQTT_CONNECT_TIMEOUT_MS {settings.connect_timeout_ms}u",
        f"#define ESPOS_MQTT_RETRY_SECONDS {settings.retry_seconds}u",
        f"#define ESPOS_MQTT_POLL_INTERVAL_MS {settings.poll_interval_ms}u", "",
    ])


def sntp_config_header(settings):
    return "\n".join([
        "// Generated by tools/python/espos_config.py. Do not edit.",
        "// ESPOS_SNTP_CONFIGURATION v1", "#pragma once",
        f"#define ESPOS_SNTP_SERVER {cpp_literal(settings.server)}",
        f"#define ESPOS_SNTP_SYNC_ON_STARTUP {str(settings.sync_on_startup).lower()}",
        f"#define ESPOS_SNTP_DAILY_SYNC {str(settings.daily_sync).lower()}",
        f"#define ESPOS_SNTP_TIMEOUT_MS {settings.timeout_ms}u", "",
    ])


def lvgl_config_header(settings, target):
    return "\n".join([
        "// Generated by tools/python/espos_config.py. Do not edit.",
        "// ESPOS_LVGL_CONFIGURATION v1", "#pragma once",
        "// Board IDs: 1=custom, 2=CrowPanel P4, 3=CrowPanel Advance 7 ESP32-S3.",
        f"#define ESPOS_LVGL_BOARD {LVGL_BOARD_IDS[settings.resolved_board(target)]}",
        f"#define ESPOS_LVGL_WIDTH {settings.width}",
        f"#define ESPOS_LVGL_HEIGHT {settings.height}",
        f"#define ESPOS_LVGL_ROTATION {settings.rotation}",
        f"#define ESPOS_LVGL_BUFFER_LINES {settings.buffer_lines}",
        f"#define ESPOS_LVGL_DOUBLE_BUFFER {1 if settings.double_buffer else 0}",
        f"#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM {1 if settings.draw_buffers_in_psram else 0}", "",
    ])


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
        "espos_sntp_config.h": sntp_config_header(config.sntp_settings),
        "espos_network_services_config.h": network_services_config_header(config.ddns_settings, config.upnp_settings),
        "espos_mqtt_config.h": mqtt_config_header(config.mqtt_settings),
        "espos_services_config.h": services_header(config.services, cpp_literal) + "#define ESPOS_SERVICE_FILE_ROOT " + cpp_literal(config.fat_storage.mount_path if config.fat_filesystem and config.fat_storage else "") + "\n",
        "espos_lvgl_config.h": lvgl_config_header(config.lvgl_settings, config.target),
    }
    try:
        outputs.update(service_outputs(config, PROJECT_ROOT, output_dir))
    except ServiceError as error:
        raise ConfigError(str(error)) from None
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

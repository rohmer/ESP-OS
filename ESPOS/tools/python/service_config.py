"""Optional ESP-OS service settings. Secrets are read only for active services."""
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath
import csv
import json
import re
from urllib.parse import urlsplit

LIBRARIES = ("ota_manager", "runtime_settings", "diagnostics", "app_state", "mdns_service", "http_service", "mqtt_outbox")
DEFAULTS = {
    "ota_manager": {"enabled": False, "url": "", "ca_certificate": "", "require_signed": True, "auto_reboot": False,
                    "flash_capacity_mib": 4, "slot_size_kib": 0},
    "runtime_settings": {"enabled": False, "partition": "nvs", "namespace": "espos_cfg", "require_encryption": False},
    "diagnostics": {"enabled": False, "interval_ms": 1000, "watchdog_timeout_ms": 0, "core_dump": False},
    "app_state": {"enabled": False, "queue_capacity": 32},
    "mdns_service": {"enabled": False, "hostname": "esp-os", "instance": "ESP-OS"},
    "http_service": {"enabled": False, "port": 8081, "tls": False, "server_certificate": "", "private_key_file": "", "token_file": ""},
    "mqtt_outbox": {"enabled": False, "directory": "/fat/mqtt-outbox", "max_bytes": 262144, "max_records": 256, "retry_ms": 1000},
}
RANGES = {("ota_manager", "flash_capacity_mib"): (2, 128), ("ota_manager", "slot_size_kib"): (0, 65536),
          ("diagnostics", "interval_ms"): (100, 3600000), ("diagnostics", "watchdog_timeout_ms"): (0, 60000),
          ("app_state", "queue_capacity"): (1, 128), ("http_service", "port"): (1, 65535),
          ("mqtt_outbox", "max_bytes"): (4096, 16777216), ("mqtt_outbox", "max_records"): (1, 4096),
          ("mqtt_outbox", "retry_ms"): (100, 3600000)}

class ServiceError(ValueError):
    pass

@dataclass(frozen=True)
class ServiceSettings:
    values: dict = field(default_factory=lambda: {name: dict(value) for name, value in DEFAULTS.items()})
    material: dict = field(default_factory=dict, repr=False)
    inputs: tuple = ()
    provided: frozenset = field(default_factory=frozenset, repr=False)

    def enabled(self, name):
        return self.values[name]["enabled"]

    @property
    def any_enabled(self):
        return any(self.enabled(name) for name in LIBRARIES)

def _text(value, name, maximum, empty=True):
    try:
        valid = isinstance(value, str) and (empty or value) and len(value.encode("utf-8")) <= maximum and not any(ord(c)<32 or 127<=ord(c)<=159 for c in value)
    except UnicodeError:
        valid = False
    if not valid:
        raise ServiceError(f"{name} must be UTF-8 text of at most {maximum} bytes without controls")
    return value

def _input(path, base, name, limit, pem=None):
    candidate = Path(path)
    if not candidate.is_absolute():
        candidate = base / candidate
    try:
        candidate = candidate.resolve(strict=True)
        if not candidate.is_file():
            raise ValueError
        with candidate.open("rb") as stream:
            raw = stream.read(limit + 1)
        text = raw.decode("ascii")
    except (OSError, ValueError, UnicodeError):
        raise ServiceError(f"{name} must be a readable ASCII file") from None
    if len(raw)>limit or b"\0" in raw:
        raise ServiceError(f"{name} exceeds its size limit or contains NUL")
    if pem and (f"-----BEGIN {pem}-----" not in text or f"-----END {pem}-----" not in text):
        raise ServiceError(f"{name} requires PEM {pem} blocks")
    if pem == "CERTIFICATE" and "PRIVATE KEY" in text:
        raise ServiceError(f"{name} must not contain private keys")
    return candidate.as_posix(), text

def parse(value, base):
    if not isinstance(value, dict) or any(name not in DEFAULTS for name in value):
        raise ServiceError("services must be a mapping containing only supported service names")
    normalized = {}
    for name, defaults in DEFAULTS.items():
        section = value.get(name, {})
        if not isinstance(section, dict) or any(key not in defaults for key in section):
            raise ServiceError(f"services.{name} contains an unknown field or is not a mapping")
        section = {**defaults, **section}
        for key, default in defaults.items():
            item = section[key]; label = f"services.{name}.{key}"
            if type(default) is bool and type(item) is not bool:
                raise ServiceError(f"{label} must be true or false")
            if type(default) is int:
                minimum, maximum = RANGES[(name,key)]
                if type(item) is not int or not minimum<=item<=maximum:
                    raise ServiceError(f"{label} must be from {minimum} to {maximum}")
            if isinstance(default, str):
                _text(item, label, 2048)
        normalized[name] = section
    for key in ("partition", "namespace"):
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,15}", normalized["runtime_settings"][key]):
            raise ServiceError(f"services.runtime_settings.{key} must be 1–15 ASCII letters, digits, underscores or hyphens")
    if normalized["runtime_settings"]["namespace"] == "espos_secrets":
        raise ServiceError("The public settings namespace must differ from espos_secrets")
    mdns = normalized["mdns_service"]
    if not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?", mdns["hostname"]):
        raise ServiceError("services.mdns_service.hostname must be one ASCII DNS label")
    _text(mdns["instance"], "services.mdns_service.instance", 63, False)
    ota = normalized["ota_manager"]
    if ota["flash_capacity_mib"] not in (2,4,8,16,32,64,128):
        raise ServiceError("services.ota_manager.flash_capacity_mib must be a supported power of two from 2 to 128")
    if ota["slot_size_kib"] and (ota["slot_size_kib"]<512 or ota["slot_size_kib"]%64):
        raise ServiceError("services.ota_manager.slot_size_kib must be zero or a multiple of 64 KiB, at least 512 KiB")
    if ota["url"]:
        _text(ota["url"], "services.ota_manager.url", 1023)
        try:
            url = urlsplit(ota["url"])
            if (not ota["url"].startswith("https://") or not url.hostname or
                url.username is not None or url.password is not None or "#" in ota["url"] or
                "\\" in ota["url"] or any(ord(c) > 126 or c.isspace() for c in ota["url"])):
                raise ValueError
            _ = url.port
        except ValueError:
            raise ServiceError("services.ota_manager.url must be an HTTPS URL without credentials or fragments") from None
    outbox = normalized["mqtt_outbox"]
    directory = PurePosixPath(outbox["directory"])
    if (not outbox["directory"].startswith("/") or ".." in outbox["directory"] or
        "\\" in outbox["directory"] or len(directory.parts)<2 or
        outbox["directory"].endswith("/") or "//" in outbox["directory"] or
        "." in outbox["directory"].split("/") or len(outbox["directory"].encode("utf-8"))>160):
        raise ServiceError("services.mqtt_outbox.directory must be a bounded absolute mount path without traversal")
    material = {}; inputs = []
    def read(section, key, maximum, kind=None):
        path = normalized[section][key]
        if not path:
            raise ServiceError(f"services.{section}.{key} is required for this service")
        resolved, contents = _input(path, Path(base), f"services.{section}.{key}", maximum, kind)
        normalized[section][key] = resolved; material[(section,key)] = contents; inputs.append(resolved)
        return contents
    if ota["enabled"] and ota["ca_certificate"]:
        read("ota_manager", "ca_certificate", 65536, "CERTIFICATE")
    http = normalized["http_service"]
    if http["enabled"]:
        token = read("http_service", "token_file", 98)
        # Text editors may add one LF or CRLF. Whitespace inside the token is
        # never stripped, and more than two trailing bytes are not accepted.
        trailing = len(token) - len(token.rstrip("\r\n"))
        if trailing > 2:
            raise ServiceError("services.http_service.token_file permits at most two ending CR/LF bytes")
        token = token.rstrip("\r\n")
        if not 32<=len(token)<=96 or any(not 33<=ord(c)<=126 for c in token):
            raise ServiceError("services.http_service.token_file must contain 32–96 visible ASCII bytes")
        material[("http_service", "token_file")] = token
        if http["tls"]:
            read("http_service", "server_certificate", 65536, "CERTIFICATE")
            key = read("http_service", "private_key_file", 65536)
            if ("ENCRYPTED" in key or not any(f"-----BEGIN {kind}PRIVATE KEY-----" in key and f"-----END {kind}PRIVATE KEY-----" in key for kind in ("", "RSA ", "EC "))):
                raise ServiceError("services.http_service.private_key_file requires an unencrypted PEM private key")
    provided = frozenset((name, key) for name, section in value.items() for key in section)
    return ServiceSettings(normalized, material, tuple(inputs), provided)

def header(settings, cpp_literal):
    lines = ["// ESPOS_OPTIONAL_SERVICES v1: private generated configuration; do not commit.", "#pragma once"]
    for name in LIBRARIES:
        lines.append(f"#define ESPOS_SERVICE_{name.upper()}_ENABLED {int(settings.enabled(name))}")
    prefixes = {"ota_manager":"OTA", "runtime_settings":"SETTINGS", "diagnostics":"DIAGNOSTICS", "app_state":"STATE", "mdns_service":"MDNS", "http_service":"HTTP", "mqtt_outbox":"OUTBOX"}
    for name, section in settings.values.items():
        for key, value in section.items():
            if key == "enabled":
                continue
            if key in ("ca_certificate", "server_certificate", "private_key_file", "token_file"):
                value = settings.material.get((name,key), "")
                key = {"ca_certificate":"ca_pem", "server_certificate":"server_cert_pem", "private_key_file":"private_key_pem", "token_file":"token"}[key]
            literal = str(value).lower() if type(value) is bool else str(value)+"u" if type(value) is int else cpp_literal(value)
            lines.append(f"#define ESPOS_{prefixes[name]}_{key.upper()} {literal}")
    return "\n".join(lines) + "\n"

def sdk_defaults(settings, libraries):
    lines = ["# ESPOS_OPTIONAL_SERVICES v1"]
    if libraries["mdns_service"]:
        lines += ["CONFIG_MDNS_ENABLE_CONSOLE_CLI=n", "CONFIG_MDNS_ENABLE_BROWSE=n"]
    if libraries["ota_manager"]:
        lines += ["CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y", "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y"]
    if libraries["http_service"] and settings.values["http_service"]["tls"]:
        lines += ["CONFIG_ESP_HTTPS_SERVER_ENABLE=y", "CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y"]
    diag = settings.values["diagnostics"]
    if libraries["diagnostics"] and diag["watchdog_timeout_ms"]:
        lines += ["CONFIG_ESP_TASK_WDT_EN=y", "CONFIG_ESP_TASK_WDT_INIT=y", f"CONFIG_ESP_TASK_WDT_TIMEOUT_S={(diag['watchdog_timeout_ms']+999)//1000}"]
    if libraries["diagnostics"] and diag["core_dump"]:
        lines += ["CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y", "CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF=y"]
    return "\n".join(lines) + "\n"


# Partition generation is deliberately pure. The root configuration writer
# publishes these artifacts atomically; this module never writes a project CSV,
# erases a filesystem, provisions encryption or invokes a flashing tool.
_MINIMAL_PARTITIONS = """nvs,data,nvs,0x9000,0x6000
phy_init,data,phy,0xf000,0x1000
factory,app,factory,0x10000,0x100000
"""
_GENERATED_CSV = "partitions.services.generated.csv"
_SECTOR = 0x1000
_APP_ALIGNMENT = 0x10000


@dataclass(frozen=True)
class Partition:
    name: str
    kind: str
    subtype: str
    offset: int
    size: int
    flags: str = ""

    @property
    def app(self):
        return self.kind == "app" or self.kind in ("0", "0x00", "0x0")

    @property
    def end(self):
        return self.offset + self.size


def _number(text):
    """ESP-IDF CSV decimal/hex numbers and K/M suffixes, without expressions."""
    text = text.strip()
    match = re.fullmatch(r"(0[xX][0-9a-fA-F]+|[0-9]+)([kKmM]?)", text)
    if not match:
        raise ServiceError("Service partition table contains an invalid number")
    value = int(match[1], 16 if match[1].lower().startswith("0x") else 10)
    value *= {"": 1, "k": 1024, "m": 1048576}[match[2].lower()]
    if value > 128 * 1048576:
        raise ServiceError("Service partition number exceeds supported flash capacity")
    return value


def _align(value, alignment):
    return (value + alignment - 1) // alignment * alignment


def _subtype(partition, symbolic, numeric):
    if partition.subtype == symbolic:
        return True
    try:
        return _number(partition.subtype) == numeric
    except ServiceError:
        return False


def _data(partition):
    return partition.kind in ("data", "1", "0x1", "0x01")


def parse_partitions(contents, capacity):
    """Validate and resolve one IDF CSV. Public for tests and tooling previews."""
    if not isinstance(contents, str) or len(contents.encode("utf-8")) > 65536:
        raise ServiceError("Service partition table exceeds 64 KiB")
    parts, names, cursor = [], set(), 0x9000
    for line in contents.splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        try:
            fields = next(csv.reader([line], strict=True))
        except csv.Error:
            raise ServiceError("Malformed service partition CSV") from None
        fields = [value.strip() for value in fields]
        if (not 5 <= len(fields) <= 6 or
            not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,15}", fields[0]) or
            fields[0] in names):
            raise ServiceError("Malformed or duplicate service partition label")
        names.add(fields[0])
        kind = fields[1].lower()
        if kind not in ("app", "data"):
            if _number(kind) > 255:
                raise ServiceError("Service partition type is out of range")
            kind = str(_number(kind))
        app = kind in ("app", "0")
        alignment = _APP_ALIGNMENT if app else _SECTOR
        offset = _number(fields[3]) if fields[3] else _align(cursor, alignment)
        size = _number(fields[4])
        if (offset < 0x9000 or offset % alignment or not size or size % _SECTOR or
            offset + size > capacity):
            raise ServiceError("Service partition alignment or configured flash capacity is invalid")
        flags = fields[5] if len(fields) == 6 else ""
        if any(flag not in ("encrypted", "readonly") for flag in flags.split(":")) and flags:
            raise ServiceError("Service partition table contains unsupported flags")
        part = Partition(fields[0], kind, fields[2].lower(), offset, size, flags)
        if any(part.offset < old.end and old.offset < part.end for old in parts):
            raise ServiceError("Service partition table contains overlapping regions")
        parts.append(part)
        cursor = part.end
    if not parts or not any(part.app for part in parts):
        raise ServiceError("Service partition table requires an application partition")
    return parts


def _read_table(path):
    try:
        with path.open("rb") as stream:
            raw = stream.read(65537)
        if len(raw) > 65536:
            raise ValueError
        return raw.decode("utf-8-sig")
    except (OSError, UnicodeError, ValueError):
        raise ServiceError("Cannot read the bounded service base partition table") from None


def _base_table(config, source_root):
    """Prefer a project's selected CSV; never silently replace it with a BSP CSV."""
    for filename in ("sdkconfig.project.defaults", "sdkconfig.defaults"):
        defaults = source_root / filename
        if not defaults.is_file():
            continue
        contents = _read_table(defaults)
        active = re.findall(r"^CONFIG_PARTITION_TABLE_CUSTOM=(y|n)\s*$", contents, re.M)
        names = re.findall(r'^CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="([^"\r\n]+)"\s*$', contents, re.M)
        if names and (not active or active[-1] == "y"):
            path = Path(names[-1])
            if not path.is_absolute():
                path = source_root / path
            return _read_table(path), (defaults.resolve(), path.resolve())
    candidates = ["partitions.ota.csv", "partitions.services.csv"]
    if config.fat_filesystem and config.fat_storage is not None:
        candidates.append("partitions.fat.csv")
    candidates.append("partitions.csv")
    for filename in candidates:
        path = source_root / filename
        if path.is_file():
            return _read_table(path), (path.resolve(),)
    if config.profile == "minimal":
        return _MINIMAL_PARTITIONS, ()
    board = config.lvgl_settings.resolved_board(config.target) if config.lvgl_enabled else "custom"
    filename = {"crowpanel_p4": "partitions.crowpanel.csv",
                "crowpanel_advance_7_s3": "partitions.crowpanel-advance7.csv"}.get(board, "partitions.ngram.csv")
    path = source_root / filename
    if not path.is_file():
        # Generated projects may share source through an external ESPOS checkout.
        path = Path(__file__).resolve().parents[2] / filename
    return _read_table(path), (path.resolve(),)


def _append_fat(config, parts, capacity):
    fat = config.fat_storage
    if not config.fat_filesystem or fat is None or fat.backend != "internal_flash":
        return parts
    existing = [part for part in parts if part.name == fat.partition_label]
    size = fat.partition_size_kib * 1024
    if existing:
        part = existing[0]
        if not _data(part) or not _subtype(part, "fat", 0x81) or part.size != size:
            raise ServiceError("Existing FAT partition does not match the configured label, subtype and size")
        return parts
    offset = _align(max(part.end for part in parts), _SECTOR)
    if offset + size > capacity:
        raise ServiceError("Configured FAT partition does not fit while preserving existing data offsets")
    return parts + [Partition(fat.partition_label, "data", "fat", offset, size)]


def _core_partition(parts):
    found = [part for part in parts if _data(part) and _subtype(part, "coredump", 3)]
    if len(found) > 1 or any(part.name == "coredump" and part not in found for part in parts):
        raise ServiceError("Conflicting coredump partitions in service base layout")
    if found and found[0].size < 0x10000:
        raise ServiceError("The service coredump partition must be at least 64 KiB")
    return found[0] if found else None


def _gaps(occupied, capacity, alignment):
    start = 0x9000
    for part in sorted(occupied, key=lambda part: part.offset):
        aligned = _align(start, alignment)
        if aligned < part.offset:
            yield aligned, part.offset
        start = max(start, part.end)
    start = _align(start, alignment)
    if start < capacity:
        yield start, capacity


def _reserve(parts, capacity, name, kind, subtype, size, alignment):
    if any(part.name == name for part in parts):
        raise ServiceError("Service layout contains a reserved partition label")
    for start, end in _gaps(parts, capacity, alignment):
        if size <= end - start:
            part = Partition(name, kind, subtype, start, size)
            parts.append(part)
            return part
    raise ServiceError("Service partitions do not fit the configured flash while preserving existing data/FAT/ngram offsets")


def _ota_layout(parts, capacity, slot_kib, core_dump):
    slots = [[part for part in parts if part.app and _subtype(part, f"ota_{index}", 0x10 + index)]
             for index in range(2)]
    metadata = [part for part in parts if _data(part) and _subtype(part, "ota", 0)]
    if slots[0] or slots[1] or metadata:
        if (len(slots[0]) != 1 or len(slots[1]) != 1 or len(metadata) != 1 or
            metadata[0].size < 0x2000 or slots[0][0].size != slots[1][0].size or
            slots[0][0].size < 0x80000 or slots[0][0].size % _APP_ALIGNMENT):
            raise ServiceError("Existing OTA layout requires two equal aligned slots of at least 512 KiB and valid otadata")
        if slot_kib and slots[0][0].size != slot_kib * 1024:
            raise ServiceError("Existing OTA slot sizes differ from the configured slot_size_kib")
        if core_dump and not _core_partition(parts):
            _reserve(parts, capacity, "coredump", "data", "coredump", 0x10000, _SECTOR)
        return parts
    apps = [part for part in parts if part.app]
    if len(apps) != 1:
        raise ServiceError("OTA conversion requires one base application partition")
    # Remove only the factory/application region. Every existing data range,
    # including readonly ngram and FAT, remains at its original offset and size.
    parts = [part for part in parts if not part.app]
    _reserve(parts, capacity, "otadata", "data", "ota", 0x2000, _SECTOR)
    if core_dump and not _core_partition(parts):
        _reserve(parts, capacity, "coredump", "data", "coredump", 0x10000, _SECTOR)
    if slot_kib:
        size = slot_kib * 1024
    else:
        lengths = sorted(((end - start) // _APP_ALIGNMENT * _APP_ALIGNMENT
                          for start, end in _gaps(parts, capacity, _APP_ALIGNMENT)), reverse=True)
        size = (lengths[0] // (2 * _APP_ALIGNMENT) * _APP_ALIGNMENT) if lengths else 0
        if len(lengths) > 1:
            size = max(size, lengths[1])
    if size < 0x80000 or size % _APP_ALIGNMENT:
        raise ServiceError("Two aligned OTA slots of at least 512 KiB do not fit the configured flash")
    _reserve(parts, capacity, "ota_0", "app", "ota_0", size, _APP_ALIGNMENT)
    _reserve(parts, capacity, "ota_1", "app", "ota_1", size, _APP_ALIGNMENT)
    return parts


def _csv(parts):
    lines = ["# ESPOS_OPTIONAL_SERVICES v1: existing data offsets retained.",
             "# Name,Type,SubType,Offset,Size,Flags"]
    for part in sorted(parts, key=lambda part: part.offset):
        lines.append(f"{part.name},{part.kind},{part.subtype},0x{part.offset:x},0x{part.size:x},{part.flags}")
    return "\n".join(lines) + "\n"


def outputs(config, source_root, output_dir):
    """Return generated filename->text artifacts for root's atomic writer.

    `source_root` is the directory containing the user's SDK project/YAML and
    its selected CSV/defaults. `output_dir` is the generated build directory.
    The helper validates existing project layouts before using them, converts
    a single application into two equal OTA slots when needed, and adds FAT or
    a 64-KiB crash partition without moving any existing data partition.
    """
    libraries = {name: getattr(config, name) for name in LIBRARIES}
    defaults = sdk_defaults(config.services, libraries)
    if config.app_state and config.lvgl_enabled:
        defaults += ("CONFIG_LV_USE_LABEL=y\nCONFIG_LV_USE_BAR=y\n"
                     "CONFIG_LV_USE_SLIDER=y\nCONFIG_LV_USE_SWITCH=y\n")
    result = {"sdkconfig.services.defaults": defaults,
              "espos_service_partitions.cmake": "# ESPOS_OPTIONAL_SERVICES v1\nset(ESPOS_SERVICE_PARTITION_INPUTS)\n"}
    core_dump = libraries["diagnostics"] and config.services.values["diagnostics"]["core_dump"]
    if not libraries["ota_manager"] and not core_dump:
        return result
    ota = config.services.values["ota_manager"]
    capacity_mib = ota["flash_capacity_mib"]
    board = config.lvgl_settings.resolved_board(config.target) if config.lvgl_enabled else "custom"
    if (board in ("crowpanel_p4", "crowpanel_advance_7_s3") and
        ("ota_manager", "flash_capacity_mib") not in config.services.provided):
        capacity_mib = 16
    capacity = capacity_mib * 1048576
    contents, inputs = _base_table(config, Path(source_root))
    parts = _append_fat(config, parse_partitions(contents, capacity), capacity)
    if libraries["ota_manager"]:
        parts = _ota_layout(parts, capacity, ota["slot_size_kib"], core_dump)
    elif not _core_partition(parts):
        offset = _align(max(part.end for part in parts), _SECTOR)
        if offset + 0x10000 > capacity:
            raise ServiceError("A 64 KiB coredump partition does not fit while preserving existing partitions")
        parts.append(Partition("coredump", "data", "coredump", offset, 0x10000))
    table = _csv(parts)
    parse_partitions(table, capacity) # Validate the complete result again.
    result[_GENERATED_CSV] = table
    generated = (Path(output_dir).resolve() / _GENERATED_CSV).as_posix()
    result["sdkconfig.services.defaults"] += (
        "CONFIG_PARTITION_TABLE_CUSTOM=y\n"
        f"CONFIG_PARTITION_TABLE_CUSTOM_FILENAME={json.dumps(generated, ensure_ascii=False)}\n"
        f"CONFIG_ESPTOOLPY_FLASHSIZE_{capacity_mib}MB=y\n")
    # CMake escapes are separate from C++ and Kconfig string escaping.
    def quote(path):
        return '"' + path.as_posix().replace("$", "\\$").replace(";", "\\;").replace('"', '\\"') + '"'
    result["espos_service_partitions.cmake"] = (
        "# ESPOS_OPTIONAL_SERVICES v1\nset(ESPOS_SERVICE_PARTITION_INPUTS\n" +
        "".join(f"    {quote(path)}\n" for path in inputs) + ")\n")
    return result

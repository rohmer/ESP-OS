"""Verify a completed build uses the selected local Wi-Fi baseline."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re


COMPONENTS = {"esp_wifi", "wpa_supplicant", "lwip", "esp_netif", "esp_netif_stack",
              "esp_event", "esp_http_server", "nvs_flash", "esp_phy", "esp_coex"}


def verify(build: Path) -> dict:
    description = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
    project = Path(description["project_path"]).resolve()
    vendor = project / "third_party/wifi/components"
    selection = (build / "generated/espos_components.cmake").read_text(encoding="utf-8")
    match = re.search(r"set\(ESPOS_USE_WIFI\s+(ON|OFF)\)", selection)
    if not match:
        raise RuntimeError("Missing generated Wi-Fi selection")
    enabled = match.group(1) == "ON"
    info = description["build_component_info"]
    selected = COMPONENTS & info.keys()
    sources = [Path(entry["file"]).resolve() for entry in json.loads(
        (build / "compile_commands.json").read_text(encoding="utf-8"))]
    if (project / "main/OOBE_AP.cpp" in sources) != enabled:
        raise RuntimeError("Provisioning source does not match wifi.enabled")
    if enabled:
        if missing := {"esp_wifi", "esp_netif", "esp_http_server", "nvs_flash"} - selected:
            raise RuntimeError(f"Missing Wi-Fi services: {sorted(missing)}")
        for component in selected:
            expected = vendor / component
            if Path(info[component]["dir"]).resolve() != expected:
                raise RuntimeError(f"{component} is not using the bundled source")
            if any(not Path(source).resolve().is_relative_to(expected)
                   for source in info[component]["sources"]):
                raise RuntimeError(f"{component} has sources outside its local component")
        sdk_components = Path(description["idf_path"]).resolve() / "components"
        for source in sources:
            if any(source.is_relative_to(sdk_components / name) for name in COMPONENTS):
                raise RuntimeError(f"An SDK network source is still compiled: {source}")
        config = Path(description["config_file"]).read_text(encoding="utf-8").splitlines()
        if "CONFIG_ESP_WIFI_ENABLED=y" in config and "CONFIG_APP_NO_BLOBS=y" not in config:
            ninja = (build / "build.ninja").read_text(encoding="utf-8").replace("$:", ":").lower()
            radio_components = ["esp_wifi", "esp_phy"]
            if any(f"CONFIG_{option}=y" in config for option in (
                    "ESP_COEX_SW_COEXIST_ENABLE", "ESP_COEX_EXTERNAL_COEXIST_ENABLE")):
                radio_components.append("esp_coex")
            for component in radio_components:
                archive_dir = (vendor / component / "lib" / description["target"]).as_posix().lower()
                if archive_dir not in ninja:
                    raise RuntimeError(f"Link inputs do not reference the bundled {component} libraries")
    elif selected:
        raise RuntimeError(f"Wi-Fi-disabled build includes network components: {sorted(selected)}")
    return {"status": "verified", "target": description["target"], "wifi_enabled": enabled,
            "local_network_components": sorted(selected),
            "firmware_bytes": (build / description["app_bin"]).stat().st_size}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(verify(args.build_dir.resolve()), indent=2))

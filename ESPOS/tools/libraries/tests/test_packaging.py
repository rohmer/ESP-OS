from __future__ import annotations

import importlib.util
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("package_libraries", HERE / "package_libraries.py")
pack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pack)
runner_spec = importlib.util.spec_from_file_location("library_runner", HERE / "templates" / "test_library.py")
runner = importlib.util.module_from_spec(runner_spec)
runner_spec.loader.exec_module(runner)


class PackagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="espos-package-test-")
        self.folder = Path(self.temporary.name)
        self.root = self.folder / "source"
        self.root.mkdir()
        subprocess.run(["git", "init", "--quiet", str(self.root)], check=True, capture_output=True)

    def tearDown(self):
        self.temporary.cleanup()

    def write(self, path, content="source\n"):
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content, encoding="utf-8")
        return target

    def manifest(self):
        return {"version": 1, "owner": "example", "source_root": "ESPOS", "libraries": [
            {"id": "demo", "display_name": "Demo", "repo": "ESP-OS-Demo", "path": "ESPOS/components/demo",
             "sdk_component_name": "demo", "dependency_ids": ["grasp"], "extras": [
                 {"source": "ESPOS/docs/demo.md", "destination": "docs/demo.md"},
                 {"source": "ESPOS/tests/demo", "destination": "tests/native_external"}]},
            {"id": "grasp", "repo": "ESP-OS-Grasp", "path": "ESPOS/components/grasp", "dependency_ids": []}]}

    def demo(self):
        self.write(".gitignore", "*.ignored\n")
        self.write("ESPOS/components/demo/CMakeLists.txt", '''cmake_minimum_required(VERSION 3.22)
if(NOT TARGET grasp::grasp)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../grasp" "${CMAKE_CURRENT_BINARY_DIR}/grasp")
endif()
add_library(demo INTERFACE)
''')
        self.write("ESPOS/components/demo/README.md", "[guide](../../docs/demo.md#test) [web](https://example.com/../../docs/demo.md)\n")
        self.write("ESPOS/docs/demo.md", "guide\n")
        self.write("ESPOS/components/demo/vendor/README.md", "[upstream](../../docs/demo.md)\n")
        self.write("ESPOS/components/demo/vendor/LICENSE", "Copyright upstream\r\nAll rights reserved.\n")
        self.write("ESPOS/components/grasp/CMakeLists.txt", "add_library(grasp INTERFACE)\nadd_library(grasp::grasp ALIAS grasp)\n")
        self.write("ESPOS/tests/demo/CMakeLists.txt", "cmake_minimum_required(VERSION 3.22)\nproject(DemoTests LANGUAGES NONE)\nenable_testing()\n")

    def test_snapshot_preserves_worktree_and_vendor_but_excludes_artifacts(self):
        self.demo()
        tracked = self.write("ESPOS/components/demo/changed.h", "before\n")
        deleted = self.write("ESPOS/components/demo/deleted.h")
        subprocess.run(["git", "-C", str(self.root), "add", "."], check=True, capture_output=True)
        tracked.write_text("dirty contents\n", encoding="utf-8")
        deleted.unlink()
        self.write("ESPOS/components/demo/new.h", "untracked\n")
        self.write("ESPOS/components/demo/build_info.h", "source header\n")
        self.write("ESPOS/components/demo/private.ignored")
        self.write("ESPOS/components/demo/build-test/generated.h")
        self.write("ESPOS/components/demo/managed_components/vendor.cpp")
        self.write("ESPOS/components/demo/.env", "TOKEN=private\n")
        self.write("ESPOS/components/demo/key.pem", "-----BEGIN RSA PRIVATE KEY-----\nsecret\n")
        self.write("ESPOS/components/demo/.env.example", "TOKEN=\n")
        output = self.folder / "packages"
        packages = pack.package_libraries(self.root, self.manifest(), output, only={"demo"})
        package = packages[0]
        self.assertEqual((package / "changed.h").read_text(), "dirty contents\n")
        self.assertTrue((package / "new.h").exists())
        self.assertTrue((package / "build_info.h").exists())
        self.assertTrue((package / ".env.example").exists())
        for name in ("deleted.h", "private.ignored", "build-test", "managed_components", ".env", "key.pem"):
            self.assertFalse((package / name).exists(), name)
        self.assertEqual((package / "vendor/LICENSE").read_bytes(), (self.root / "ESPOS/components/demo/vendor/LICENSE").read_bytes())
        self.assertEqual((package / "vendor/README.md").read_bytes(), (self.root / "ESPOS/components/demo/vendor/README.md").read_bytes())
        self.assertIn("[guide](docs/demo.md#test)", (package / "README.md").read_text())
        self.assertIn("https://example.com/../../docs/demo.md", (package / "README.md").read_text())
        self.assertIn("espos_require_dependency(grasp", (package / "CMakeLists.txt").read_text())
        self.assertIn("add_subdirectory", (self.root / "ESPOS/components/demo/CMakeLists.txt").read_text())
        with self.assertRaises(FileExistsError):
            pack.package_libraries(self.root, self.manifest(), output, only={"demo"})

    def test_runner_restores_current_package_and_external_fixtures(self):
        self.demo()
        self.write("ESPOS/docs/demo.md", "[component](../components/demo/README.md)\n")
        package = pack.package_libraries(self.root, self.manifest(), self.folder / "packages", only={"demo"})[0]
        (package / "fresh.h").write_text("fresh package\n")
        metadata = json.loads((package / ".espos-library.json").read_text())
        workspace = self.folder / "workspace"
        self.write("ESPOS/components/demo/stale.h", "parent only\n")
        runner.materialize(package, workspace, metadata)
        self.assertEqual((workspace / "ESPOS/components/demo/fresh.h").read_text(), "fresh package\n")
        self.assertTrue((workspace / "ESPOS/tests/demo/CMakeLists.txt").exists())
        self.assertIn("../components/demo/README.md", (workspace / "ESPOS/docs/demo.md").read_text())
        self.assertIn("../../docs/demo.md#test", (workspace / "ESPOS/components/demo/README.md").read_text())
        self.assertEqual(metadata["test_suites"][0]["package"], "tests/native_external")
        with self.assertRaises(ValueError):
            runner.select_suites(metadata, "missing")

    def test_driver_core_and_canonical_header_exports(self):
        self.write("ESPOS/components/Drivers/Driver.h", "#pragma once\n")
        self.write("ESPOS/components/Drivers/GPIO/GpioDriver/PinOwnership.h", "#pragma once\n")
        self.write("ESPOS/components/Drivers/GPIO/GpioDriver/GpioDriver.cpp", '#include "PinOwnership.h"\n')
        manifest = {"owner": "example", "libraries": [
            {"id": "driver_core", "repo": "Core", "path": "ESPOS/components/Drivers/Core", "sdk_component_name": "espos_driver_core", "extras": [
                {"source": "ESPOS/components/Drivers/Driver.h", "destination": "Driver.h"}]},
            {"id": "driver_gpio", "repo": "GPIO", "path": "ESPOS/components/Drivers/GPIO/GpioDriver", "sdk_component_name": "espos_driver_gpio", "dependency_ids": ["driver_core"], "sdk_requires": ["esp_driver_gpio"]}]}
        core, gpio = pack.package_libraries(self.root, manifest, self.folder / "packages")
        self.assertIn("INTERFACE", (core / "CMakeLists.txt").read_text())
        self.assertIn("espos_driver_core esp_driver_gpio", (gpio / "CMakeLists.txt").read_text())
        self.assertTrue((gpio / "include/GPIO/GpioDriver/PinOwnership.h").exists())

    def test_commit_pins_are_full_and_update_without_recopy(self):
        self.demo()
        output = self.folder / "packages"
        package = pack.package_libraries(self.root, self.manifest(), output, only={"demo"})[0]
        sha = "a" * 40
        self.assertEqual(pack.update_locks(output, {"grasp": sha}), 1)
        self.assertIn(sha, (package / "cmake/ESPOSDependencyPins.cmake").read_text())
        lock_file = self.folder / "locks.json"
        lock_file.write_text(json.dumps({"grasp": "main"}))
        with self.assertRaises(ValueError):
            pack.load_locks(lock_file)

    def test_hash_verified_upstream_asset_overrides_parent_ignored_extension(self):
        self.demo()
        asset = self.write("ESPOS/components/demo/upstream/fonts/ja.map", "public font map\n")
        self.write(".gitignore", "*.map\n")
        self.write("ESPOS/components/demo/UPSTREAM.json", json.dumps({"files_sha256": {
            "fonts/ja.map": hashlib.sha256(asset.read_bytes()).hexdigest()}}))
        manifest = self.manifest()
        manifest["libraries"][0]["license"] = {"third_party": [{"path": "upstream", "provenance_files": ["UPSTREAM.json"]}]}
        package = pack.package_libraries(self.root, manifest, self.folder / "packages", only={"demo"})[0]
        self.assertEqual((package / "upstream/fonts/ja.map").read_bytes(), asset.read_bytes())
        self.assertIn("!/upstream/fonts/ja.map", (package / ".gitignore").read_text())
        asset.write_text("changed upstream data\n")
        with self.assertRaisesRegex(ValueError, "Pinned upstream hash differs"):
            pack.verified_upstream_files(self.root, manifest)

    def test_gnss_sdk_adapter_declares_all_native_transport_headers(self):
        manifest = json.loads((HERE / "libraries.json").read_text())
        by_id = {library["id"]: library for library in manifest["libraries"]}
        gnss = by_id["driver_sparkfun_gnss"]
        required = {"esp_driver_i2c", "esp_driver_gpio", "esp_driver_spi", "esp_driver_uart"}
        self.assertTrue(required.issubset(gnss["sdk_requires"]))
        self.assertTrue(required.issubset(pack.SDK_DRIVER_REQUIREMENTS["sparkfun_gnss"]))
        package = self.folder / "gnss"
        package.mkdir()
        (package / "SparkFunGnssDriver.cpp").write_text("// SDK adapter fixture\n")
        pack.generate_driver_cmake(package, gnss, by_id)
        cmake = (package / "CMakeLists.txt").read_text()
        for dependency in required | {"espos_driver_i2c"}:
            self.assertIn(dependency, cmake)

    @unittest.skipUnless(shutil.which("cmake"), "CMake is required for dependency resolver tests")
    def test_dependency_resolution_existing_adjacent_components_and_unpinned_fetch(self):
        helper = self.folder / "helper"
        helper.mkdir()
        shutil.copy2(HERE / "templates/ESPOSDependencies.cmake", helper / "ESPOSDependencies.cmake")
        (helper / "ESPOSDependencyPins.cmake").write_text('set_property(GLOBAL PROPERTY ESPOS_PEER_grasp_NAME "ESP-OS-Grasp")\n')
        for case in ("existing", "adjacent", "components", "unpinned"):
            with self.subTest(case=case):
                base = self.folder / case
                source = base / "demo"
                source.mkdir(parents=True)
                content = f'cmake_minimum_required(VERSION 3.22)\nproject(Test LANGUAGES NONE)\ninclude("{helper.as_posix()}/ESPOSDependencies.cmake")\n'
                configure_args = ["-G", "Ninja"] if shutil.which("ninja") else []
                if case == "existing":
                    content += "add_library(grasp INTERFACE)\nadd_library(grasp::grasp ALIAS grasp)\n"
                elif case in ("adjacent", "components"):
                    peer = base / "grasp" if case == "adjacent" else base / "checkouts/ESP-OS-Grasp"
                    peer.mkdir(parents=True)
                    (peer / "CMakeLists.txt").write_text("add_library(grasp INTERFACE)\nadd_library(grasp::grasp ALIAS grasp)\n")
                    if case == "components":
                        configure_args.append("-DESPOS_COMPONENTS_DIR=" + str(peer.parent))
                else:
                    configure_args.append("-DESPOS_FETCH_DEPENDENCIES=ON")
                content += "espos_require_dependency(grasp TARGET grasp::grasp)\n"
                (source / "CMakeLists.txt").write_text(content)
                result = subprocess.run(["cmake", "-S", str(source), "-B", str(base / "build")] + configure_args, capture_output=True, text=True)
                if case == "unpinned":
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("40-character commit pin", result.stdout + result.stderr)
                else:
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

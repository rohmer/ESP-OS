"""Storage configuration contract and generated firmware boundary tests."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))
import espos_config


class FatStorageConfigurationTests(unittest.TestCase):
    def document(self, backend="internal_flash"):
        return {"espos": {"name": "fat-node", "profile": "minimal"},
                "libraries": {"fat_filesystem": True},
                "fat_filesystem": {"backend": backend}}

    def spi(self, **extra):
        document = self.document("sdspi")
        document["fat_filesystem"]["sdspi"] = {"host": 2, "clk": 4, "mosi": 5, "miso": 6, "cs": 7, **extra}
        return document

    def mmc(self, width=1):
        document = self.document("sdmmc")
        document["fat_filesystem"]["sdmmc"] = {"width": width, "clk": 4, "cmd": 5, "d0": 6}
        if width == 4:
            document["fat_filesystem"]["sdmmc"].update(d1=7, d2=8, d3=9)
        return document

    def test_legacy_library_selection_does_not_create_or_mount_storage(self):
        document = self.document()
        del document["fat_filesystem"]
        config = espos_config.validate(document)
        self.assertTrue(config.fat_filesystem)
        self.assertIsNone(config.fat_storage)
        self.assertIn("set(ESPOS_CONFIGURED_FAT_STORAGE OFF)", espos_config.cmake_source(config))
        self.assertNotIn("configured::mount", espos_config.cpp_source(config))
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            espos_config.generate(config, output)
            self.assertFalse((output / "espos_fat_storage").exists())

    def test_disabled_selection_retains_incomplete_sd_preferences_without_component(self):
        document = self.document("sdmmc")
        document["libraries"]["fat_filesystem"] = False
        config = espos_config.validate(document, target="esp32c3")
        self.assertEqual(config.fat_storage.sdmmc.d0, -1)
        self.assertIn("set(ESPOS_CONFIGURED_FAT_STORAGE OFF)", espos_config.cmake_source(config))

    def test_flash_partition_must_match_before_mount_and_format_is_explicit(self):
        config = espos_config.validate(self.document())
        source = espos_config.fat_storage_cpp(config.fat_storage)
        header = espos_config.fat_storage_header(config.fat_storage)
        self.assertIn("const Volume& volume()", header)
        self.assertIn("mount(bool formatIfMountFailed = false)", header)
        self.assertIn("partitionSizeBytes = 524288u", header)
        self.assertLess(source.index("partition->size != partitionSizeBytes"), source.index("configuredVolume.mountFlash("))
        self.assertIn("ESP_PARTITION_SUBTYPE_DATA_FAT", source)
        self.assertIn("config.format_if_mount_failed = formatIfMountFailed", source)
        self.assertNotIn(".format()", source)
        self.assertNotIn("new ", source)
        self.assertNotIn("FAT_FLASH_IN_PROJECT", espos_config.fat_storage_cmake(config.fat_storage))

    def test_mount_paths_validate_utf8_bytes_and_prevent_source_injection(self):
        for value in (None, "", "/", "fat", "/fat/", "/fat//x", "/./fat", "/fat/..", "/a\\b", "/a\n", "/a\x00", "/" + "a" * 13, "/" + "é" * 7, "/\ud800"):
            with self.subTest(value=repr(value)):
                document = self.document()
                document["fat_filesystem"]["mount_path"] = value
                with self.assertRaises(espos_config.ConfigError):
                    espos_config.validate(document)
        document = self.document()
        document["fat_filesystem"]["mount_path"] = "/" + "é" * 6
        config = espos_config.validate(document)
        self.assertIn('"\\x2f' + '\\xc3\\xa9' * 6 + '"', espos_config.fat_storage_header(config.fat_storage))
        document["fat_filesystem"]["mount_path"] = '/fat"x'
        self.assertIn('"/fat\\"x"', espos_config.fat_storage_header(espos_config.validate(document).fat_storage))

    def test_partition_limits_labels_and_boolean_numeric_inputs(self):
        for value in (True, 0, 63, 65, 16385, "512"):
            with self.subTest(size=value):
                document = self.document()
                document["fat_filesystem"]["partition_size_kib"] = value
                with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)
        for value in ("", "a" * 17, "-storage", "bad,label", "日本", 'a"b', None):
            with self.subTest(label=value):
                document = self.document()
                document["fat_filesystem"]["partition_label"] = value
                with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)
        for value in (64, 512, 16384):
            document = self.document()
            document["fat_filesystem"].update(partition_label="_store-1", partition_size_kib=value)
            self.assertEqual(espos_config.validate(document).fat_storage.partition_size_kib, value)

    def test_strict_mapping_and_nested_setting_validation(self):
        invalid = (None, [], {"backend": "flash"}, {"typo": 1}, {"sdspi": {"typo": 1}},
                   {"sdmmc": {"width": 2}}, {"sdmmc": {"width": True}}, {"sdmmc": {"slot": 2}},
                   {"sdspi": {"host": 1}}, {"sdspi": {"clk": True}}, {"sdspi": {"clk": 64}})
        for value in invalid:
            with self.subTest(value=value):
                document = self.document()
                document["fat_filesystem"] = value
                with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)

    def test_target_gpio_masks_duplicates_i2c_conflicts_and_flash_reservations(self):
        for extra in ({"clk": -1}, {"miso": 22}, {"clk": 48, "mosi": 48}, {"cs": 27}):
            with self.subTest(extra=extra), self.assertRaises(espos_config.ConfigError):
                espos_config.validate(self.spi(**extra))
        document = self.spi()
        document["espos"]["profile"] = "full"
        document["i2c"] = [{"id": "sensor", "sda": 4, "scl": 8}]
        with self.assertRaisesRegex(espos_config.ConfigError, "already used"):
            espos_config.validate(document)
        # ESP32 input-only MISO is legal; that same GPIO is illegal as clock.
        document = self.spi(clk=18, mosi=23, miso=34, cs=5)
        espos_config.validate(document, target="esp32")
        document["fat_filesystem"]["sdspi"].update(clk=34, miso=19)
        with self.assertRaisesRegex(espos_config.ConfigError, "output-capable"):
            espos_config.validate(document, target="esp32")

    def test_sdmmc_requires_supported_target_and_fixed_target_routes(self):
        with self.assertRaisesRegex(espos_config.ConfigError, "no SDMMC"):
            espos_config.validate(self.mmc(), target="esp32c3")
        with self.assertRaisesRegex(espos_config.ConfigError, "fixed SDMMC slot"):
            espos_config.validate(self.mmc(), target="esp32")
        document = self.mmc(4)
        document["fat_filesystem"]["sdmmc"].update(clk=14, cmd=15, d0=2, d1=4, d2=12, d3=13)
        self.assertEqual(espos_config.validate(document, target="esp32").fat_storage.sdmmc.width, 4)
        document["fat_filesystem"]["sdmmc"].update(slot=0, clk=6, cmd=11, d0=7, d1=8, d2=9, d3=10)
        with self.assertRaisesRegex(espos_config.ConfigError, "default flash"):
            espos_config.validate(document, target="esp32")

    def test_logical_spi_host_is_translated_to_sdk_enum_and_capability_checked(self):
        config = espos_config.validate(self.spi(host=3), target="esp32s3")
        self.assertIn("configuredBus = SPI3_HOST", espos_config.fat_storage_cpp(config.fat_storage))
        with self.assertRaisesRegex(espos_config.ConfigError, "unavailable"):
            espos_config.validate(self.spi(host=3), target="esp32c3")
        with self.assertRaisesRegex(espos_config.ConfigError, "no SDK storage capabilities"):
            espos_config.validate(self.spi(), target="unknown-target")

    def test_one_and_four_bit_sdmmc_disable_unused_pins_preserve_sdk_deinit_flags(self):
        for width in (1, 4):
            with self.subTest(width=width):
                source = espos_config.fat_storage_cpp(espos_config.validate(self.mmc(width)).fat_storage)
                self.assertIn(f"host.flags |= SDMMC_HOST_FLAG_{width}BIT", source)
                self.assertIn("host.flags &= ~(SDMMC_HOST_FLAG_1BIT", source)
                self.assertNotIn("host.flags = SDMMC", source)
                self.assertIn(f"slot.width = {width}", source)
                self.assertIn("slot.d1 = static_cast<gpio_num_t>(-1)" if width == 1 else "slot.d1 = static_cast<gpio_num_t>(7)", source)
                self.assertIn("esp_gpio_is_reserved(", source)

    def test_regeneration_switches_backend_then_removes_only_owned_files(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            config = espos_config.validate(self.document())
            espos_config.generate(config, output)
            generated = output / "espos_fat_storage"
            expected = {"espos_fat_storage.h", "espos_fat_storage.cpp", "espos_fat_startup.cpp", "CMakeLists.txt"}
            self.assertEqual({f.name for f in generated.iterdir()}, expected)
            before = {f.name: f.stat().st_mtime_ns for f in generated.iterdir()}
            espos_config.generate(config, output)
            self.assertEqual(before, {f.name: f.stat().st_mtime_ns for f in generated.iterdir()})
            espos_config.generate(espos_config.validate(self.spi()), output)
            self.assertNotIn("esp_partition_find_first", (generated / "espos_fat_storage.cpp").read_text())
            self.assertIn("PRIV_REQUIRES esp_hw_support esp_driver_spi", (generated / "CMakeLists.txt").read_text())
            (generated / "keep.txt").write_text("application-owned", encoding="utf-8")
            document = self.document()
            document["libraries"]["fat_filesystem"] = False
            espos_config.generate(espos_config.validate(document), output)
            self.assertEqual({f.name for f in generated.iterdir()}, {"keep.txt"})
            self.assertIn("set(ESPOS_CONFIGURED_FAT_STORAGE OFF)", (output / "espos_components.cmake").read_text())

    def test_all_configured_backends_generate_startup_before_application(self):
        for document in (self.document(), self.mmc(), self.spi()):
            with self.subTest(backend=document["fat_filesystem"]["backend"]), tempfile.TemporaryDirectory() as directory:
                output = Path(directory)
                config = espos_config.validate(document)
                espos_config.generate(config, output)
                source = (output / "espos_fat_storage/espos_fat_startup.cpp").read_text()
                cmake = (output / "espos_fat_storage/CMakeLists.txt").read_text()
                self.assertIn("storage::mount(false)", source)
                self.assertNotIn("mount(true)", source)
                self.assertIn("if (storage::volume().mounted()) return", source)
                self.assertIn("esp_err_to_name(result)", source)
                self.assertIn("formatting disabled", source)
                self.assertIn("__attribute__((weak))", source)
                wrapper = source[source.index('extern "C" ESPOS_FAT_WEAK void __wrap_app_main'):]
                self.assertLess(wrapper.index("espos_fat_storage_startup();"), wrapper.index("__real_app_main();"))
                self.assertIn("WHOLE_ARCHIVE TRUE", cmake)
                self.assertIn('"-Wl,--wrap=app_main"', cmake)
                self.assertIn('"espos_fat_startup.cpp"', cmake)
                self.assertIn('extern "C" esp_err_t espos_fat_storage_start()', source)
                self.assertIn('extern "C" bool espos_fat_storage_ready()', source)
                implementation = (output / "espos_fat_storage/espos_fat_storage.cpp").read_text()
                self.assertIn('extern "C" esp_err_t espos_fat_storage_stop()', implementation)
                self.assertIn("return result;", source)
                self.assertIn("espos_startup_uses_aspect", wrapper)
                self.assertIn("if (!managed) espos_fat_storage_startup();", wrapper)

    def test_cli_target_selection_prevents_wrong_target_build(self):
        import yaml
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / "config.yaml"
            config.write_text(yaml.safe_dump(self.spi(host=3)), encoding="utf-8")
            command = [sys.executable, espos_config.__file__, "validate", str(config), "--target"]
            process = subprocess.run(command + ["esp32c3"], capture_output=True, text=True)
            self.assertEqual(process.returncode, 2)
            self.assertIn("unavailable", process.stderr)
            process = subprocess.run(command + ["esp32s3"], capture_output=True, text=True)
            self.assertEqual(process.returncode, 0, process.stderr)

    def test_missing_or_invalid_capability_data_reports_config_error(self):
        for error in (FileNotFoundError(), ValueError("invalid JSON")):
            with patch.object(Path, "read_text", side_effect=error):
                with self.assertRaisesRegex(espos_config.ConfigError, "no SDK storage capabilities"):
                    espos_config.validate(self.spi())

    def test_content_directory_requires_enabled_internal_flash_and_existing_tree(self):
        for value in (None, True, [], "missing;directory", "bad\npath"):
            with self.subTest(value=value):
                document = self.document()
                document["fat_filesystem"]["content_directory"] = value
                with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)
        with tempfile.TemporaryDirectory() as directory:
            for backend, enabled in (("sdmmc", True), ("sdspi", True), ("internal_flash", False)):
                with self.subTest(backend=backend, enabled=enabled):
                    document = self.document(backend)
                    document["libraries"]["fat_filesystem"] = enabled
                    document["fat_filesystem"]["content_directory"] = directory
                    with self.assertRaisesRegex(espos_config.ConfigError, "internal_flash"):
                        espos_config.validate(document)
            source = Path(directory) / "missing"
            document = self.document()
            document["fat_filesystem"]["content_directory"] = str(source)
            with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)
            source.write_text("file instead of directory")
            with self.assertRaises(espos_config.ConfigError): espos_config.validate(document)

    def test_relative_host_content_uses_yaml_parent_and_preserves_spaces(self):
        import yaml
        with tempfile.TemporaryDirectory() as directory:
            parent = Path(directory)
            (parent / "host contents").mkdir()
            (parent / "host contents" / "long filename.txt").write_text("seed")
            document = self.document()
            document["fat_filesystem"]["content_directory"] = "host contents"
            config_path = parent / "espos.yaml"
            config_path.write_text(yaml.safe_dump(document))
            settings = espos_config.load_configuration(config_path).fat_storage
            self.assertEqual(Path(settings.content_directory), parent / "host contents")
            self.assertTrue(Path(settings.content_directory).is_absolute())

    def test_optional_content_image_registers_native_flash_and_each_build_guard(self):
        with tempfile.TemporaryDirectory() as directory:
            parent = Path(directory)
            source = parent / "Host files ${literal} ]=]"
            source.mkdir()
            (source / "SEED.TXT").write_text("first seed")
            document = self.document()
            document["fat_filesystem"]["content_directory"] = str(source)
            config = espos_config.validate(document)
            output = parent / "generated"
            espos_config.generate(config, output)
            image = (output / "espos_fat_image.cmake").read_text()
            self.assertIn("fatfs_create_spiflash_image(storage", image)
            self.assertIn("FLASH_IN_PROJECT", image)
            self.assertIn("add_dependencies(fatfs_storage_bin espos_fat_content_validate)", image)
            self.assertIn("validate-fat-content", image)
            self.assertIn("CONFIG_WL_SECTOR_SIZE", image)
            self.assertIn("${literal}", image)
            self.assertIn("[==[", image)  # CMake literals cannot interpolate host path syntax.
            metadata = json.loads((output / "espos_fat_image.json").read_text())
            self.assertEqual(metadata, {"partition_label": "storage", "content_directory": source.as_posix(), "partition_size_bytes": 524288})
            self.assertFalse((output / "espos_fat_storage" / "SEED.TXT").exists())
            # Clearing the option removes all flash-image registration and manifest.
            document["fat_filesystem"]["content_directory"] = ""
            espos_config.generate(espos_config.validate(document), output)
            self.assertNotIn("FLASH_IN_PROJECT", (output / "espos_fat_image.cmake").read_text())
            self.assertFalse((output / "espos_fat_image.json").exists())

    def test_content_names_and_configured_filename_limits_are_validated(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory)
            (source / "LONG FILE NAME.TXT").write_text("seed")
            espos_config.validate_fat_content_directory(source)
            with self.assertRaisesRegex(espos_config.ConfigError, "long filename"):
                espos_config.validate_fat_content_directory(source, long_names=False)
            with self.assertRaisesRegex(espos_config.ConfigError, "unsupported FAT"):
                espos_config.validate_fat_content_directory(source, max_name=8)
            (source / "LONG FILE NAME.TXT").unlink()
            (source / "VALID.TXT").write_text("seed")
            espos_config.validate_fat_content_directory(source, long_names=False)
            (source / "NESTED").mkdir()
            (source / "NESTED" / "FILE.TXT").write_text("nested seed")
            espos_config.validate_fat_content_directory(source)

    def test_casefold_collision_is_rejected_before_native_generator(self):
        from unittest.mock import MagicMock
        with tempfile.TemporaryDirectory() as directory:
            seed = Path(directory) / "SEED.TXT"
            seed.write_text("seed")
            entries = []
            for name in ("SEED.TXT", "seed.txt"):
                entry = MagicMock(name="entry")
                entry.name = name
                entry.path = str(Path(directory) / name)
                entry.stat.return_value = seed.stat()
                entry.is_symlink.return_value = False
                entries.append(entry)
            scanner = MagicMock()
            scanner.__enter__.return_value = iter(entries)
            with patch.object(os, "scandir", return_value=scanner):
                with self.assertRaisesRegex(espos_config.ConfigError, "collide ignoring case"):
                    espos_config.validate_fat_content_directory(Path(directory))

    def test_symlink_is_rejected_without_reading_outside_source_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            source.mkdir()
            outside = Path(directory) / "outside.txt"
            outside.write_text("must never become part of the image")
            link = source / "LINK.TXT"
            try:
                link.symlink_to(outside)
            except OSError:
                self.skipTest("Creating symlinks is unavailable for this Windows user")
            with self.assertRaisesRegex(espos_config.ConfigError, "symbolic links"):
                espos_config.validate_fat_content_directory(source)

    def test_reparse_points_and_invalid_fat_names_fail_on_every_platform(self):
        from types import SimpleNamespace
        from unittest.mock import MagicMock
        import stat
        with tempfile.TemporaryDirectory() as directory:
            for name in ("bad:name", "bad?name", "trailing.", "trailing ", "bad\x01name", "x" * 256, "LINK.TXT", "café.txt", "Ελληνικά.txt", "emoji_😀.txt"):
                with self.subTest(name=repr(name)):
                    entry = MagicMock(name="entry")
                    entry.name = name
                    entry.path = str(Path(directory) / name)
                    entry.stat.return_value = SimpleNamespace(st_mode=stat.S_IFREG, st_file_attributes=0x400)
                    entry.is_symlink.return_value = name == "LINK.TXT"
                    scanner = MagicMock()
                    scanner.__enter__.return_value = iter([entry])
                    with patch.object(os, "scandir", return_value=scanner):
                        with self.assertRaises(espos_config.ConfigError):
                            espos_config.validate_fat_content_directory(Path(directory))

    def test_unicode_contents_and_selected_host_path_are_allowed(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "höst directory"
            source.mkdir()
            (source / "UNICODE.TXT").write_text("Spanish español; Greek Ελληνικά; emoji 😀", encoding="utf-8")
            document = self.document()
            document["fat_filesystem"]["content_directory"] = str(source)
            self.assertEqual(Path(espos_config.validate(document).fat_storage.content_directory), source)

    def test_large_content_is_rejected_before_native_file_reads(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory)
            with (source / "LARGE.BIN").open("wb") as target:
                target.truncate(600 * 1024)
            document = self.document()
            document["fat_filesystem"]["content_directory"] = str(source)
            with self.assertRaisesRegex(espos_config.ConfigError, "source files exceed"):
                espos_config.validate(document)
            document["fat_filesystem"]["partition_size_kib"] = 1024
            espos_config.validate(document)

    def test_build_guard_detects_new_files_without_regenerating_yaml(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory)
            (source / "VALID.TXT").write_text("seed")
            command = [sys.executable, espos_config.__file__, "validate-fat-content", str(source), "--long-filenames", "0"]
            process = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(process.returncode, 0, process.stderr)
            (source / "new long filename.txt").write_text("requires LFN")
            process = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(process.returncode, 2)
            self.assertIn("long filename support", process.stderr)


if __name__ == "__main__":
    unittest.main()

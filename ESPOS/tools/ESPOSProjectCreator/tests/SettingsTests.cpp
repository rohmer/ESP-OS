#include "Settings.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-settings-tests-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path file = root / "settings.conf";
    Fixture() { check(fs::create_directory(root), "Settings fixture must be new"); }
    ~Fixture() {
        try {
            if (fs::weakly_canonical(root).parent_path() == parent &&
                root.filename().u8string().rfind(".espos-settings-tests-", 0) == 0)
                fs::remove_all(root);
        } catch (...) {}
    }
    void put(const std::string& content) const {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output << content;
        output.close();
        check(bool(output), "Unable to write settings fixture");
    }
};

void test_defaults_and_legacy_settings() {
    Fixture fixture;
    auto options = load_settings(fixture.file, {});
    check(!options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Missing settings must preserve the new library defaults");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nname \"legacy project\"\nprofile \"minimal\"\ncore_mqtt_agent \"1\"\n");
    options = load_settings(fixture.file, {});
    check(options.project_name == "legacy project" && options.core_mqtt && options.core_mqtt_agent,
          "Old settings and their existing dependencies must still load");
    check(!options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Old minimal settings must retain new library defaults");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"full\"\n");
    options = load_settings(fixture.file, {});
    check(options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Old full-profile settings must include their task scheduler dependency");
}

void test_all_library_round_trips() {
    Fixture fixture;
    unsigned cases = 0;
    for (unsigned full = 0; full < 2; ++full) {
        for (unsigned withLvgl = 0; withLvgl < (full ? 2u : 1u); ++withLvgl) {
            for (unsigned mask = 0; mask < 512; ++mask) {
                Options options;
                options.profile = full ? Profile::Full : Profile::Minimal;
                options.lvgl = withLvgl != 0;
                options.task_scheduler = (mask & 1) != 0;
                options.grasp = (mask & 2) != 0;
                options.vault = (mask & 4) != 0;
                options.amqp = (mask & 8) != 0;
                options.coap = (mask & 16) != 0;
                options.dds = (mask & 32) != 0;
                options.lwm2m = (mask & 64) != 0;
                options.websocket = (mask & 128) != 0;
                options.fat_filesystem = (mask & 256) != 0;
                options.core_mqtt_agent = true;
                options.core_sntp = true;
                options.core_json = true;
                options.core_pkcs11 = true;
                options.source_root = fixture.root / "source with spaces";
                options.output_parent = fixture.root / "output with spaces";
                options.project_name = "saved-project";
                HostPreferences host;
                host.serial_port = "COM7";
                host.monitor_baud = 230400;
                host.qemu_trace_port = 45679;
                save_settings(fixture.file, options, host);
                const auto loaded = load_settings(fixture.file, {});
                check(loaded.task_scheduler == (options.task_scheduler || full != 0),
                      "Task scheduler selection/dependency did not round trip");
                check(loaded.grasp == (options.grasp || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.lvgl),
                      "Grasp selection/dependency did not round trip");
                check(loaded.vault == options.vault && loaded.amqp == options.amqp && loaded.coap == options.coap && loaded.dds == options.dds && loaded.lwm2m == options.lwm2m && loaded.websocket == options.websocket && loaded.fat_filesystem == options.fat_filesystem,
                      "Application library selections did not round trip");
                check(loaded.profile == options.profile && loaded.lvgl == options.lvgl,
                      "Profile or LVGL settings changed during round trip");
                check(loaded.core_mqtt && loaded.core_mqtt_agent && loaded.core_sntp &&
                      loaded.core_json && loaded.core_pkcs11,
                      "New library persistence changed existing core library settings");
                check(loaded.source_root == options.source_root && loaded.output_parent == options.output_parent &&
                      loaded.project_name == options.project_name,
                      "Paths or project name changed during library settings round trip");
                const auto loadedHost = load_host_preferences(fixture.file);
                check(loadedHost.serial_port == host.serial_port && loadedHost.monitor_baud == host.monitor_baud &&
                      loadedHost.qemu_trace_port == host.qemu_trace_port,
                      "New library persistence changed host preferences");
                ++cases;
            }
        }
    }
    check(cases == 1536, "The complete valid library/profile/LVGL matrix was not exercised");
}

void test_explicit_settings_and_normalization() {
    Fixture fixture;
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"minimal\"\ntask_scheduler \"0\"\n"
                "grasp \"0\"\nvault \"0\"\namqp \"0\"\ncoap \"0\"\ndds \"0\"\nlwm2m \"0\"\n");
    auto options = load_settings(fixture.file, {});
    check(!options.task_scheduler && !options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "All optional libraries must remain deselected without dependencies");
    for (const auto* dependency : {"vault", "amqp", "coap", "dds", "lwm2m", "websocket", "lvgl"}) {
        fixture.put(std::string("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"full\"\n") +
                    "grasp \"0\"\n" + dependency + " \"1\"\n");
        options = load_settings(fixture.file, {});
        check(options.grasp, "A loaded Grasp-dependent library must select Grasp");
        check(options.task_scheduler, "Full profile must select Task Scheduler");
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"minimal\"\ngrasp \"0\"\nfat_filesystem \"1\"\n");
    options = load_settings(fixture.file, {});
    check(options.fat_filesystem && !options.grasp && !options.task_scheduler && !options.wifi,
          "SDK FAT filesystem must not add Grasp, task scheduler or Wi-Fi");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"minimal\"\nlvgl \"1\"\n"
                "grasp \"0\"\n");
    options = load_settings(fixture.file, {});
    check(!options.lvgl && !options.grasp,
          "An unsupported minimal-profile LVGL selection must not retain a false Grasp dependency");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\ntask_scheduler \"yes\"\nfuture_library \"0\"\n"
                "grasp \"invalid\"\nvault \"2\"\namqp \"-1\"\ncoap \"-1\"\ndds \"-1\"\nlwm2m \"-1\"\n");
    options = load_settings(fixture.file, {});
    check(!options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Invalid saved library values must retain safe defaults");
}

void test_fat_storage_round_trip() {
    Fixture fixture;
    Options options;
    options.fat_filesystem = true;
    options.fat_mount_path = "/documents";
    options.fat_partition_label = "fat-data";
    options.fat_partition_size_kib = 768;
    options.fat_content_directory = fixture.root / "host content";
    options.fat_sdmmc_width = 4; options.fat_sdmmc_slot = 0;
    options.fat_sdmmc_clk = 4; options.fat_sdmmc_cmd = 5; options.fat_sdmmc_d0 = 6;
    options.fat_sdmmc_d1 = 7; options.fat_sdmmc_d2 = 8; options.fat_sdmmc_d3 = 9;
    options.fat_sdspi_host = 3; options.fat_sdspi_clk = 10; options.fat_sdspi_mosi = 11;
    options.fat_sdspi_miso = 12; options.fat_sdspi_cs = 13;
    for (const auto backend : {FatStorage::LibraryOnly, FatStorage::InternalFlash, FatStorage::Sdmmc, FatStorage::Sdspi}) {
        options.fat_backend = backend;
        save_settings(fixture.file, options, {});
        const auto loaded = load_settings(fixture.file, {});
        check(loaded.fat_backend == backend && loaded.fat_filesystem && loaded.fat_mount_path == "/documents" &&
              loaded.fat_partition_label == "fat-data" && loaded.fat_partition_size_kib == 768 &&
              loaded.fat_content_directory == options.fat_content_directory,
              "FAT common and flash preferences did not round trip");
        check(loaded.fat_sdmmc_width == 4 && loaded.fat_sdmmc_slot == 0 && loaded.fat_sdmmc_clk == 4 &&
              loaded.fat_sdmmc_cmd == 5 && loaded.fat_sdmmc_d0 == 6 && loaded.fat_sdmmc_d1 == 7 &&
              loaded.fat_sdmmc_d2 == 8 && loaded.fat_sdmmc_d3 == 9 && loaded.fat_sdspi_host == 3 &&
              loaded.fat_sdspi_clk == 10 && loaded.fat_sdspi_mosi == 11 && loaded.fat_sdspi_miso == 12 && loaded.fat_sdspi_cs == 13,
              "Inactive SD backend preferences were lost");
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nfat_backend \"unknown\"\nfat_partition_size_kib \"65\"\nfat_sdspi_host \"1\"\nfat_sdmmc_clk \"999\"\n");
    const auto loaded = load_settings(fixture.file, {});
    check(loaded.fat_backend == FatStorage::LibraryOnly && loaded.fat_partition_size_kib == 512 &&
          loaded.fat_sdspi_host == 2 && loaded.fat_sdmmc_clk == -1, "Malformed FAT preferences must retain defaults");
}
} // namespace

int main() {
    try {
        test_defaults_and_legacy_settings();
        test_all_library_round_trips();
        test_explicit_settings_and_normalization();
        test_fat_storage_round_trip();
        std::cout << "Library settings defaults, compatibility, 1536 round trips and dependencies passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Settings test failed: " << error.what() << '\n';
        return 1;
    }
}

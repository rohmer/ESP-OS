#include "Settings.h"
#include "LvglConfiguration.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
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
    check(options.lvgl_board == "automatic" && options.lvgl_width == 1024 && options.lvgl_height == 600 &&
          options.lvgl_rotation == 0 && options.lvgl_buffer_lines == 16 && !options.lvgl_double_buffer &&
          !options.lvgl_draw_buffers_in_psram,
          "Missing settings changed legacy display defaults");
    check(!options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Missing settings must preserve the new library defaults");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nname \"legacy project\"\nprofile \"minimal\"\ncore_mqtt_agent \"1\"\n");
    options = load_settings(fixture.file, {});
    check(options.project_name == "legacy project" && options.mqtt && options.mqtt_agent && !options.core_mqtt && !options.core_mqtt_agent,
          "Old settings and their existing dependencies must still load");
    check(options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Old minimal settings must retain new library defaults");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"full\"\n");
    options = load_settings(fixture.file, {});
    check(options.task_scheduler && options.grasp && !options.vault && !options.amqp && !options.coap && !options.dds && !options.lwm2m && !options.websocket && !options.fat_filesystem,
          "Old full-profile settings must include their task scheduler dependency");
}

void test_native_tools_replace_legacy_backend_settings() {
    Fixture fixture;
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nname \"existing-project\"\n"
                "platformio \"1\"\npio_executable \"C:/old/pio.exe\"\n"
                "idf_path \"C:/SDK/esp-idf\"\nidf_python \"C:/SDK/python.exe\"\n"
                "cmake_executable \"C:/SDK/cmake.exe\"\nserial_port \"COM7\"\n");
    const auto options = load_settings(fixture.file, {});
    const auto host = load_host_preferences(fixture.file);
    check(options.project_name == "existing-project" && host.serial_port == "COM7" &&
          host.tools.idf_path == fs::path("C:/SDK/esp-idf") &&
          host.tools.idf_python == fs::path("C:/SDK/python.exe") &&
          host.tools.cmake_executable == fs::path("C:/SDK/cmake.exe"),
          "Removing an old backend must preserve project and native-tool preferences");
    save_settings(fixture.file, options, host);
    std::ifstream input(fixture.file, std::ios::binary);
    const std::string saved((std::istreambuf_iterator<char>(input)), {});
    check(saved.find("platformio") == std::string::npos && saved.find("pio_executable") == std::string::npos,
          "Native preferences must not retain obsolete backend settings");
    const auto restored = load_host_preferences(fixture.file);
    check(restored.tools.idf_path == host.tools.idf_path && restored.tools.idf_python == host.tools.idf_python &&
          restored.tools.cmake_executable == host.tools.cmake_executable && restored.serial_port == host.serial_port,
          "Native SDK paths changed while saving migrated preferences");
}

void test_lvgl_display_settings() {
    Fixture fixture;
    for (const auto* board : {"automatic", "custom", "crowpanel_p4", "crowpanel_advance_7_s3"}) {
        for (const unsigned rotation : {0u, 90u, 180u, 270u}) {
            for (const bool psram : {false, true}) {
                Options options;
                options.profile = Profile::Full; options.lvgl = true; options.lvgl_board = board;
                options.board = options.lvgl_board == "crowpanel_p4" ? Board::CrowPanelP4 : Board::GenericS3;
                options.lvgl_width = options.lvgl_board == "crowpanel_p4" ? 1024u : 800u;
                options.lvgl_height = options.lvgl_board == "crowpanel_p4" ? 600u : 480u;
                options.lvgl_rotation = rotation; options.lvgl_buffer_lines = 40; options.lvgl_double_buffer = rotation != 0;
                options.lvgl_draw_buffers_in_psram = psram;
                save_settings(fixture.file, options);
                const auto loaded = load_settings(fixture.file, {});
                check(loaded.lvgl && loaded.board == options.board && loaded.lvgl_draw_buffers_in_psram == psram &&
                      detail::lvgl_metadata(loaded) == detail::lvgl_metadata(options),
                      "Display board, geometry or draw-buffer settings did not round trip");
                options.lvgl = false;
                save_settings(fixture.file, options);
                const auto dormant = load_settings(fixture.file, {});
                check(!dormant.lvgl && dormant.lvgl_draw_buffers_in_psram == psram &&
                      detail::lvgl_metadata(dormant) == detail::lvgl_metadata(options),
                      "Disabling LVGL discarded retained display preferences");
            }
        }
    }
    Options defaults;
    defaults.lvgl_board = "custom"; defaults.lvgl_width = 800; defaults.lvgl_height = 480;
    defaults.lvgl_rotation = 90; defaults.lvgl_buffer_lines = 40; defaults.lvgl_double_buffer = true;
    defaults.lvgl_draw_buffers_in_psram = true;
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nlvgl_board \"unknown\"\nlvgl_width \"63\"\nlvgl_height \"4294967296\"\n"
                "lvgl_rotation \"45\"\nlvgl_buffer_lines \"0\"\nlvgl_double_buffer \"maybe\"\nlvgl_draw_buffers_in_psram \"maybe\"\n");
    const auto malformed = load_settings(fixture.file, defaults);
    check(malformed.lvgl_draw_buffers_in_psram && detail::lvgl_metadata(malformed) == detail::lvgl_metadata(defaults),
          "Malformed preferences replaced valid display defaults");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nprofile \"full\"\nlvgl \"1\"\n");
    const auto legacy = load_settings(fixture.file, {});
    check(legacy.lvgl && legacy.lvgl_board == "automatic" && legacy.lvgl_width == 1024 && legacy.lvgl_height == 600 &&
          legacy.lvgl_buffer_lines == 16 && !legacy.lvgl_double_buffer && !legacy.lvgl_draw_buffers_in_psram,
          "Old LVGL checkbox preferences no longer load with original internal-RAM defaults");
    check(load_settings(fixture.file, defaults).lvgl_draw_buffers_in_psram,
          "An absent optional PSRAM preference replaced the caller's selected default");
    defaults.board = Board::GenericS3; defaults.lvgl_board = "custom"; defaults.lvgl = true;
    for (const auto* mode : {"automatic", "quad", "octal"}) {
        defaults.lvgl_psram_mode = mode;
        save_settings(fixture.file, defaults);
        check(load_settings(fixture.file, {}).lvgl_psram_mode == mode,
              "PSRAM bus mode was not remembered");
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nlvgl_psram_mode \"wrong\"\n");
    check(load_settings(fixture.file, defaults).lvgl_psram_mode == "octal",
          "Malformed PSRAM bus mode replaced the caller's preference");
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
                options.mqtt_agent = true; options.mqtt_auto_start = false;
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
                check(loaded.task_scheduler == (options.task_scheduler || full != 0 || options.mqtt_agent),
                      "Task scheduler selection/dependency did not round trip");
                check(loaded.grasp == (options.grasp || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.lvgl || options.mqtt_agent),
                      "Grasp selection/dependency did not round trip");
                check(loaded.vault == options.vault && loaded.amqp == options.amqp && loaded.coap == options.coap && loaded.dds == options.dds && loaded.lwm2m == options.lwm2m && loaded.websocket == options.websocket && loaded.fat_filesystem == options.fat_filesystem,
                      "Application library selections did not round trip");
                check(loaded.profile == options.profile && loaded.lvgl == options.lvgl,
                      "Profile or LVGL settings changed during round trip");
                check(loaded.mqtt && loaded.mqtt_agent && !loaded.core_mqtt && !loaded.core_mqtt_agent && loaded.core_sntp &&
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
void test_boot_branding_round_trip() {
    Fixture fixture; Options options;
    options.boot_title = "Caf\xc3\xa9 \"Console\"";
    options.boot_logo = fixture.root / fs::u8path("host logo \xc3\xa9.png");
    options.boot_background_color = "#123456"; options.boot_title_color = "#abcdef";
    options.boot_text_color = "#224466"; options.boot_muted_color = "#112233";
    options.boot_bar_background_color = "#AABBCC"; options.boot_bar_color = "#44ee88"; options.boot_error_color = "#ee3355";
    save_settings(fixture.file, options, {});
    const auto loaded = load_settings(fixture.file, {});
    check(loaded.boot_title == options.boot_title && loaded.boot_logo == options.boot_logo &&
          loaded.boot_background_color == options.boot_background_color && loaded.boot_title_color == options.boot_title_color &&
          loaded.boot_text_color == options.boot_text_color && loaded.boot_muted_color == options.boot_muted_color &&
          loaded.boot_bar_background_color == options.boot_bar_background_color && loaded.boot_bar_color == options.boot_bar_color &&
          loaded.boot_error_color == options.boot_error_color, "Boot branding did not round trip with dormant logo preferences");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nboot_title \"\"\nboot_bar_color \"invalid\"\nboot_error_color \"#f00\"\n");
    const auto invalid = load_settings(fixture.file, {});
    check(invalid.boot_title == "ESP-OS" && invalid.boot_bar_color == "#45cdb1" && invalid.boot_error_color == "#f17979",
          "Malformed branding preferences must retain defaults");
}
void test_sntp_round_trip_and_dependencies() {
    Fixture fixture;
    for (unsigned flags = 0; flags < 4; ++flags) {
        Options options; options.sntp = true; options.core_sntp = false;
        options.sntp_server = "time.example.org"; options.sntp_timeout_ms = 27000;
        options.sntp_sync_on_startup = (flags & 1) != 0; options.sntp_daily_sync = (flags & 2) != 0;
        options.wifi = false; options.task_scheduler = false; options.grasp = false;
        save_settings(fixture.file, options, {}); const auto loaded = load_settings(fixture.file, {});
        check(loaded.sntp && !loaded.core_sntp && loaded.sntp_server == options.sntp_server && loaded.sntp_timeout_ms == 27000 &&
              loaded.sntp_sync_on_startup == options.sntp_sync_on_startup && loaded.sntp_daily_sync == options.sntp_daily_sync &&
              loaded.wifi == (flags != 0) && loaded.task_scheduler && loaded.grasp, "Native SNTP preferences/dependencies did not round trip");
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nsntp_server \"http://invalid\"\nsntp_timeout_ms \"999\"\nsntp_sync_on_startup \"invalid\"\n");
    const auto invalid = load_settings(fixture.file, {});
    check(!invalid.sntp && invalid.sntp_server == "pool.ntp.org" && invalid.sntp_timeout_ms == 15000 && invalid.sntp_sync_on_startup && invalid.sntp_daily_sync,
          "Invalid or legacy SNTP preferences did not retain safe defaults");
}
void test_esphome_library_round_trip() {
    Fixture fixture;
    check(!load_settings(fixture.file, {}).esphome_api, "ESPHome API must be opt-in for legacy settings");
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        for (const bool selected : {false, true}) {
            Options options;
            options.profile = profile;
            options.grasp = false;
            options.wifi = false;
            options.esphome_api = selected;
            save_settings(fixture.file, options);
            const auto restored = load_settings(fixture.file, {});
            check(restored.esphome_api == selected && restored.grasp == selected && !restored.wifi,
                  "ESPHome API must round trip with Grasp and independently of Wi-Fi");
        }
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nesphome_api \"invalid\"\n");
    check(!load_settings(fixture.file, {}).esphome_api, "Invalid ESPHome preference enabled the library");
}
void test_discovery_libraries_round_trip() {
    Fixture fixture;
    check(!load_settings(fixture.file, {}).ddns && !load_settings(fixture.file, {}).upnp,
          "DDNS and UPnP must default to off for old settings");
    for (const auto profile : {Profile::Minimal, Profile::Full}) for (unsigned flags = 0; flags < 4; ++flags) {
        Options options;
        options.profile = profile; options.grasp = false; options.wifi = false;
        options.ddns_auto_start = options.upnp_auto_start = false;
        options.ddns = (flags & 1) != 0; options.upnp = (flags & 2) != 0;
        save_settings(fixture.file, options);
        const auto restored = load_settings(fixture.file, {});
        check(restored.ddns == options.ddns && restored.upnp == options.upnp && restored.grasp == options.upnp && !restored.wifi,
              "Discovery libraries did not round trip with their actual allocator and independent Wi-Fi settings");
    }
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nddns \"invalid\"\nupnp \"invalid\"\n");
    check(!load_settings(fixture.file, {}).ddns && !load_settings(fixture.file, {}).upnp,
          "Invalid discovery preferences enabled a library");
}
void test_network_setup_and_mqtt_migration() {
    Fixture fixture;
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nddns \"1\"\nupnp \"1\"\nwifi \"0\"\ncore_mqtt_agent \"1\"\ncore_json \"1\"\n");
    auto legacy = load_settings(fixture.file, {});
    check(legacy.ddns && legacy.upnp && !legacy.ddns_auto_start && !legacy.upnp_auto_start && !legacy.wifi,
          "Old library-only preferences must not silently start new network services");
    check(legacy.mqtt && legacy.mqtt_agent && legacy.task_scheduler && legacy.grasp && legacy.core_json && !legacy.core_mqtt && !legacy.core_mqtt_agent,
          "Old MQTT preferences must migrate to the new APIs while preserving unrelated protocol flags");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nddns \"0\"\nupnp \"0\"\nwifi \"0\"\n");
    auto unchecked = load_settings(fixture.file, {});
    check(!unchecked.ddns && !unchecked.upnp && unchecked.ddns_auto_start && unchecked.upnp_auto_start && !unchecked.wifi,
          "Unchecked old network preferences must keep automatic startup as the first-use default");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nddns \"1\"\nupnp \"0\"\nwifi \"0\"\n");
    auto mixed = load_settings(fixture.file, {});
    check(mixed.ddns && !mixed.ddns_auto_start && !mixed.upnp && mixed.upnp_auto_start && !mixed.wifi,
          "Legacy network startup migration must follow each service's prior enabled state");
    Options o; o.ddns = o.upnp = o.mqtt_agent = true; o.grasp = false; o.mqtt_auto_start = false;
    o.ddns_server = "2001:db8::53"; o.ddns_zone = "example.test"; o.ddns_hostname = "kitchen.example.test";
    o.ddns_allow_unsigned_updates = true; o.ddns_protocol = "udp"; o.ddns_port = 5353;
    o.ddns_ttl_seconds = 600; o.ddns_refresh_seconds = 900; o.ddns_timeout_ms = 1234;
    o.upnp_device_name = "Kitchen & hall"; o.upnp_http_port = 8181; o.upnp_max_age_seconds = 2400;
    save_settings(fixture.file, o);
    auto loaded = load_settings(fixture.file, {});
    check(loaded.wifi && loaded.mqtt && loaded.mqtt_agent && loaded.task_scheduler && loaded.grasp,
          "Automatic network and agent dependencies did not restore");
    check(loaded.ddns_auto_start && loaded.upnp_auto_start && loaded.ddns_server == o.ddns_server &&
          loaded.ddns_zone == o.ddns_zone && loaded.ddns_hostname == o.ddns_hostname && loaded.ddns_port == 5353 &&
          loaded.ddns_allow_unsigned_updates && loaded.ddns_protocol == "udp" && loaded.ddns_ttl_seconds == 600 &&
          loaded.ddns_refresh_seconds == 900 && loaded.ddns_timeout_ms == 1234 && loaded.upnp_device_name == o.upnp_device_name &&
          loaded.upnp_http_port == 8181 && loaded.upnp_max_age_seconds == 2400,
          "Network setup fields did not round trip");
    loaded.ddns_auto_start = loaded.upnp_auto_start = false; loaded.wifi = false;
    save_settings(fixture.file, loaded);
    check(!load_settings(fixture.file, {}).wifi, "Explicit caller-started mode must preserve Wi-Fi off");
}
void test_mqtt_connection_settings_and_secret_redaction() {
    Fixture fixture;
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nmqtt_agent \"1\"\n");
    check(!load_settings(fixture.file, {}).mqtt_auto_start, "Previously enabled manual Agent must not start automatically");
    fixture.put("ESPOS_PROJECT_CREATOR_SETTINGS 1\nmqtt_agent \"0\"\n");
    check(load_settings(fixture.file, {}).mqtt_auto_start, "Previously unchecked Agent must retain automatic first-use default");
    Options o; o.mqtt_agent = true; o.mqtt_broker = "mqtt.example.test"; o.mqtt_username = "device";
    o.mqtt_password = "settings-must-never-contain-this"; o.mqtt_password_provided = true;
    o.mqtt_client_id = "kitchen"; o.mqtt_port = 9443; o.mqtt_ca_certificate = fixture.root / "ca.pem";
    o.mqtt_tls_server_name = "verified.example.test"; o.mqtt_keepalive_seconds = 90;
    o.mqtt_connect_timeout_ms = 12345; o.mqtt_retry_seconds = 17; o.mqtt_poll_interval_ms = 37;
    o.sntp_server = "time.custom.test"; o.sntp_daily_sync = false;
    save_settings(fixture.file, o);
    std::ifstream saved(fixture.file, std::ios::binary); const std::string contents((std::istreambuf_iterator<char>(saved)), {});
    check(contents.find(o.mqtt_password) == std::string::npos && contents.find("mqtt_password") == std::string::npos,
          "Global preferences contained an MQTT password or password input path");
    const auto loaded = load_settings(fixture.file, {});
    check(loaded.mqtt && loaded.mqtt_agent && loaded.mqtt_auto_start && loaded.mqtt_tls && loaded.mqtt_sync_time &&
          loaded.wifi && loaded.sntp && loaded.sntp_sync_on_startup && !loaded.sntp_daily_sync && loaded.sntp_server == "time.custom.test",
          "Automatic TLS setup did not restore clock/network dependencies or preserved SNTP settings");
    check(loaded.mqtt_password.empty() && !loaded.mqtt_password_provided && loaded.mqtt_broker == o.mqtt_broker &&
          loaded.mqtt_username == o.mqtt_username && loaded.mqtt_client_id == "kitchen" && loaded.mqtt_port == 9443 &&
          loaded.mqtt_tls_server_name == o.mqtt_tls_server_name && loaded.mqtt_ca_certificate == o.mqtt_ca_certificate &&
          loaded.mqtt_keepalive_seconds == 90 && loaded.mqtt_connect_timeout_ms == 12345 && loaded.mqtt_retry_seconds == 17 && loaded.mqtt_poll_interval_ms == 37,
          "Nonsecret MQTT fields failed to round trip, or a password was restored from global settings");
}
} // namespace

int main() {
    try {
        test_defaults_and_legacy_settings();
        test_native_tools_replace_legacy_backend_settings();
        test_lvgl_display_settings();
        test_all_library_round_trips();
        test_explicit_settings_and_normalization();
        test_fat_storage_round_trip();
        test_boot_branding_round_trip();
        test_sntp_round_trip_and_dependencies();
        test_esphome_library_round_trip();
        test_discovery_libraries_round_trip();
        test_network_setup_and_mqtt_migration();
        test_mqtt_connection_settings_and_secret_redaction();
        std::cout << "Library settings defaults, compatibility, 1536 round trips and dependencies passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Settings test failed: " << error.what() << '\n';
        return 1;
    }
}

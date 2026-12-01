#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace espos::creator {
namespace fs = std::filesystem;

enum class Board {
    CrowPanelP4, GenericS3, GenericEsp32, GenericS2, GenericC2, GenericC3,
    GenericC5, GenericC6, GenericC61, GenericH2, GenericH21, GenericH4, GenericS31
};
enum class Profile { Minimal, Full };
enum class FatStorage { LibraryOnly, InternalFlash, Sdmmc, Sdspi };
const char* fat_storage_name(FatStorage backend);
FatStorage fat_storage_for_name(const std::string& name);

struct TargetInfo {
    Board board;
    const char* id;
    const char* label;
    const char* compiler;
    bool preview;
    bool wifi;
};

const std::vector<TargetInfo>& supported_targets();
const TargetInfo& target_info(Board board);
Board board_for_target(const std::string& id);

struct Options {
    fs::path source_root, output_parent;
    std::string project_name = "my_espos";
    Board board = Board::GenericS3;
    Profile profile = Profile::Minimal;
    bool wifi = false, lvgl = false;
    std::string lvgl_board = "automatic", lvgl_psram_mode = "automatic";
    unsigned lvgl_width = 1024, lvgl_height = 600, lvgl_rotation = 0, lvgl_buffer_lines = 16;
    bool lvgl_double_buffer = false, lvgl_draw_buffers_in_psram = false;
    std::string boot_title = "ESP-OS";
    fs::path boot_logo;
    std::string boot_background_color = "#091722", boot_title_color = "#f1f7fb";
    std::string boot_text_color = "#d4e0e8", boot_muted_color = "#7e9aa9";
    std::string boot_bar_background_color = "#203542", boot_bar_color = "#45cdb1", boot_error_color = "#f17979";
    bool task_scheduler = false, grasp = true, vault = false, amqp = false, coap = false, dds = false, lwm2m = false, websocket = false, esphome_api = false, ddns = false, upnp = false, fat_filesystem = false;
    FatStorage fat_backend = FatStorage::LibraryOnly;
    std::string fat_mount_path = "/fat", fat_partition_label = "storage";
    fs::path fat_content_directory;
    unsigned fat_partition_size_kib = 512;
    int fat_sdmmc_width = 1, fat_sdmmc_slot = -1;
    int fat_sdmmc_clk = -1, fat_sdmmc_cmd = -1, fat_sdmmc_d0 = -1;
    int fat_sdmmc_d1 = -1, fat_sdmmc_d2 = -1, fat_sdmmc_d3 = -1;
    int fat_sdspi_host = 2;
    int fat_sdspi_clk = -1, fat_sdspi_mosi = -1, fat_sdspi_miso = -1, fat_sdspi_cs = -1;
    bool core_mqtt = false, core_mqtt_agent = false, core_sntp = false;
    bool core_json = false, core_pkcs11 = false;
    bool mqtt = false, mqtt_agent = false;
    bool mqtt_auto_start = true, mqtt_tls = true, mqtt_sync_time = true, mqtt_allow_plaintext_credentials = false;
    std::string mqtt_broker, mqtt_client_id, mqtt_username, mqtt_tls_server_name;
    fs::path mqtt_ca_certificate;
    unsigned mqtt_port = 8883, mqtt_keepalive_seconds = 60, mqtt_connect_timeout_ms = 5000;
    unsigned mqtt_retry_seconds = 5, mqtt_poll_interval_ms = 20;
    bool ota_manager = false, runtime_settings = false, diagnostics = false, app_state = false;
    bool mdns_service = false, http_service = false, mqtt_outbox = false;
    bool ota_auto_start = true, ota_require_signed = true, ota_auto_reboot = false;
    std::string ota_url;
    fs::path ota_ca_certificate;
    unsigned ota_flash_capacity_mib = 0, ota_slot_size_kib = 0;
    bool settings_auto_start = true, settings_require_encryption = false;
    std::string settings_partition = "nvs", settings_namespace = "espos_cfg";
    bool diagnostics_auto_start = true, diagnostics_core_dump = false;
    unsigned diagnostics_interval_ms = 1000, diagnostics_watchdog_timeout_ms = 0;
    bool state_auto_start = true;
    unsigned state_queue_capacity = 32;
    bool mdns_auto_start = true;
    std::string mdns_hostname = "esp-os", mdns_instance = "ESP-OS";
    bool http_auto_start = false, http_tls = false;
    unsigned http_port = 8081;
    fs::path http_server_certificate;
    // Input paths are transient: private files are copied to ignored project-local
    // destinations. Never save their contents or source paths in preferences.
    fs::path http_private_key_file, http_token_file;
    bool http_private_key_provided = false, http_token_provided = false;
    bool outbox_auto_start = false;
    std::string outbox_directory = "/fat/mqtt-outbox";
    unsigned outbox_max_bytes = 262144, outbox_max_records = 256, outbox_retry_ms = 1000;
    // Memory/project-local secret only; never serialize into preferences or metadata.
    std::string mqtt_password;
    bool mqtt_password_provided = false;
    // Inclusion and automatic startup are separate: older library-only exports
    // restore auto_start=false. Newly selected services default to automatic.
    bool ddns_auto_start = true, upnp_auto_start = true;
    std::string ddns_server, ddns_zone, ddns_hostname, ddns_protocol = "tcp";
    unsigned ddns_port = 53, ddns_ttl_seconds = 300, ddns_refresh_seconds = 300, ddns_timeout_ms = 3000;
    bool ddns_allow_unsigned_updates = false;
    std::string upnp_device_name = "ESP-OS";
    unsigned upnp_http_port = 8080, upnp_max_age_seconds = 1800;
    bool trace_enabled = false, trace_stream = false;
    unsigned trace_buffer_events = 1024;
    bool sntp = false, sntp_sync_on_startup = true, sntp_daily_sync = true;
    std::string sntp_server = "pool.ntp.org";
    unsigned sntp_timeout_ms = 15000;
};

struct Progress {
    std::size_t files_done = 0, total_files = 0;
    std::uintmax_t bytes_done = 0, total_bytes = 0;
    std::string status;
};

struct Result {
    fs::path project_directory;
    std::size_t files = 0;
    std::uintmax_t bytes = 0;
    std::string build_instructions;
    std::filesystem::path backup_directory;
};

// Returns a user-facing validation message, or an empty string when ready.
std::string validate(const Options& options);
std::string validate_regeneration(const Options& options);
std::string yaml(const Options& options);
// FAT-specific validation without source/output filesystem checks.
std::string validate_fat_configuration(const Options& options);
// Restores FAT fields from generated project metadata. Legacy projects retain
// LibraryOnly behavior. Returns false for missing or malformed metadata.
bool load_fat_configuration(const fs::path& project_directory, Options& options);
// Validates branding and the bounded, non-interlaced 8-bit PNG input. The build
// generator performs full PNG decompression before emitting a flash asset.
std::string validate_boot_configuration(const Options& options);
// Restores portable project branding. Older exports restore standard defaults;
// malformed metadata returns false without modifying options.
bool load_boot_configuration(const fs::path& project_directory, Options& options);
// The optional native SNTP service is managed when either automatic-sync flag
// is selected; clearing both leaves the manual/Ethernet API available.
std::string validate_sntp_configuration(const Options& options);
bool load_sntp_configuration(const fs::path& project_directory, Options& options);
std::string validate_network_services_configuration(const Options& options);
bool load_network_services_configuration(const fs::path& project_directory, Options& options);
std::string validate_mqtt_configuration(const Options& options);
bool load_mqtt_configuration(const fs::path& project_directory, Options& options, bool load_secret = true);
std::string validate_service_configuration(const Options& options);
bool load_service_configuration(const fs::path& project_directory, Options& options);
// Display geometry uses physical panel dimensions. Rotation is applied by the
// display port; fixed panel presets also require their matching ESP32 processor.
std::string validate_lvgl_configuration(const Options& options);
bool load_lvgl_configuration(const fs::path& project_directory, Options& options);
// Loads an existing Creator project's portable settings without changing files,
// starting services, or replacing host tool preferences. Only source_root is
// inherited from defaults; all project fields come from validated metadata.
// Local credentials remain private and are not marked as replacement inputs.
// Throws on incomplete/foreign/malformed projects, leaving defaults untouched.
Options load_project_options(const fs::path& project_directory, const Options& defaults = {});
Result generate(const Options& options,
                std::function<void(const Progress&)> progress = {},
                const std::atomic_bool* cancel = nullptr);
// Updates generated settings and adds missing dependencies without replacing
// existing application sources. Replaced settings and old build state are
// retained in Result::backup_directory. Failures roll back applied changes.
Result regenerate(const Options& options,
                  std::function<void(const Progress&)> progress = {},
                  const std::atomic_bool* cancel = nullptr);
}  // namespace espos::creator

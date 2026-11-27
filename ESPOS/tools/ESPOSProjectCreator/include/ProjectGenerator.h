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
    const char* platformio_board;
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
    bool platformio = false;
    bool task_scheduler = false, grasp = true, vault = false, amqp = false, coap = false, dds = false, lwm2m = false, websocket = false, fat_filesystem = false;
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
    bool trace_enabled = false, trace_stream = false;
    unsigned trace_buffer_events = 1024;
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

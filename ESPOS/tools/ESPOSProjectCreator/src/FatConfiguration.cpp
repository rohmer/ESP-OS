#include "FatConfiguration.h"
#include "LvglConfiguration.h"
#include "FatStorageTargets.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace espos::creator {
const char* fat_storage_name(FatStorage backend)
{
    switch (backend) {
    case FatStorage::LibraryOnly: return "library_only";
    case FatStorage::InternalFlash: return "internal_flash";
    case FatStorage::Sdmmc: return "sdmmc";
    case FatStorage::Sdspi: return "sdspi";
    }
    throw std::invalid_argument("Select a supported FAT storage backend.");
}

FatStorage fat_storage_for_name(const std::string& name)
{
    for (const auto mode : {FatStorage::LibraryOnly, FatStorage::InternalFlash, FatStorage::Sdmmc, FatStorage::Sdspi})
        if (name == fat_storage_name(mode)) return mode;
    throw std::invalid_argument("FAT backend must be library_only, internal_flash, sdmmc or sdspi.");
}

std::string validate_fat_configuration(const Options& options)
{
    try { fat_storage_name(options.fat_backend); } catch (const std::exception& error) { return error.what(); }
    if (!options.fat_filesystem || options.fat_backend == FatStorage::LibraryOnly) return {};
    const auto& path = options.fat_mount_path;
    if (path.size() < 2 || path.size() > 13 || path.front() != '/' || path.back() == '/' ||
        path.find("//") != std::string::npos || path.find('\\') != std::string::npos ||
        std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return "FAT mount path must be an absolute non-root path of 2 to 13 UTF-8 bytes, without trailing slash, repeated slash, backslash or control characters.";
    std::istringstream segments(path);
    for (std::string segment; std::getline(segments, segment, '/');)
        if (segment == "." || segment == "..") return "FAT mount path cannot contain . or .. segments.";
    if (options.fat_backend == FatStorage::InternalFlash) {
        if (!std::regex_match(options.fat_partition_label, std::regex("[A-Za-z0-9_][A-Za-z0-9_-]{0,15}")))
            return "FAT partition label must contain 1 to 16 ASCII letters, digits, underscores or hyphens, beginning with a letter, digit or underscore.";
        if (options.fat_partition_size_kib < 64 || options.fat_partition_size_kib > 16384 || options.fat_partition_size_kib % 4)
            return "FAT partition size must be 64 to 16384 KiB in multiples of 4 KiB.";
        if (!options.fat_content_directory.empty()) {
            const auto directory = options.fat_content_directory.generic_u8string();
            if (directory.find(';') != std::string::npos ||
                std::any_of(directory.begin(), directory.end(), [](unsigned char c) { return c < 32 || c == 127; }))
                return "FAT content directory cannot contain semicolons or control characters because it is passed to native CMake image generation.";
            std::error_code error;
            if (!fs::is_directory(options.fat_content_directory, error) || error)
                return "Select an existing FAT content directory, or clear the content directory to omit the upload image.";
        }
        return {};
    }
    const auto* chip = fat_targets::find(target_info(options.board).id);
    if (!chip) return "No FAT storage GPIO capability data is available for this processor.";
    struct Pin { const char* name; int value; bool output; int fixed; };
    std::vector<Pin> pins;
    if (options.fat_backend == FatStorage::Sdmmc) {
        if (!chip->sdmmc) return "The selected processor does not support SDMMC; use SDSPI instead.";
        if (options.fat_sdmmc_width != 1 && options.fat_sdmmc_width != 4) return "SDMMC bus width must be 1 or 4.";
        for (const int pin : {options.fat_sdmmc_clk, options.fat_sdmmc_cmd, options.fat_sdmmc_d0,
                             options.fat_sdmmc_d1, options.fat_sdmmc_d2, options.fat_sdmmc_d3})
            if (pin < -1 || pin > 63) return "SDMMC GPIO values must be -1 or between 0 and 63.";
        const int slot = options.fat_sdmmc_slot == -1 ? chip->sdmmc_default_slot : options.fat_sdmmc_slot;
        if (slot < 0 || slot > 1) return "SDMMC slot must be -1 (native default), 0 or 1.";
        const auto& fixed = chip->sdmmc_slots[static_cast<std::size_t>(slot)];
        pins = {{"CLK", options.fat_sdmmc_clk, true, fixed.clk}, {"CMD", options.fat_sdmmc_cmd, true, fixed.cmd},
                {"D0", options.fat_sdmmc_d0, true, fixed.d0}};
        if (options.fat_sdmmc_width == 4) {
            pins.push_back({"D1", options.fat_sdmmc_d1, true, fixed.d1});
            pins.push_back({"D2", options.fat_sdmmc_d2, true, fixed.d2});
            pins.push_back({"D3", options.fat_sdmmc_d3, true, fixed.d3});
        }
        if (chip->sdmmc_gpio_matrix) for (auto& pin : pins) pin.fixed = -1;
    } else {
        if (options.fat_sdspi_host != 2 && options.fat_sdspi_host != 3) return "SDSPI host must be SPI2 or SPI3.";
        if (options.fat_sdspi_host == 3 && !chip->spi3) return "The selected processor has no SPI3 host; select SPI2.";
        pins = {{"CLK", options.fat_sdspi_clk, true, -1}, {"MOSI", options.fat_sdspi_mosi, true, -1},
                {"MISO", options.fat_sdspi_miso, false, -1}, {"CS", options.fat_sdspi_cs, true, -1}};
    }
    std::set<int> used;
    for (auto& pin : pins) {
        if (pin.fixed >= 0) {
            if (pin.value != pin.fixed) return std::string("SDMMC ") + pin.name + " must use fixed GPIO " + std::to_string(pin.fixed) + " on this processor and slot.";
        }
        if (pin.value < 0 || pin.value >= 64 || !(chip->valid_mask & (std::uint64_t{1} << pin.value)))
            return std::string("Select a valid GPIO for FAT ") + pin.name + ".";
        const auto bit = std::uint64_t{1} << pin.value;
        if (pin.output && !(chip->output_mask & bit)) return std::string("FAT ") + pin.name + " requires an output-capable GPIO.";
        if (chip->reserved_mask & bit) return std::string("FAT ") + pin.name + " uses a GPIO reserved by the default flash connection.";
        if (!used.insert(pin.value).second) return "FAT SD card signals must use distinct GPIO pins.";
    }
    return {};
}

namespace detail {
bool flash_storage(const Options& options) { return options.fat_filesystem && options.fat_backend == FatStorage::InternalFlash; }
namespace {
std::string quote(const std::string& value)
{
    std::ostringstream stream;
    stream << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') stream << '\\' << c;
        else if (c < 32) stream << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<unsigned>(c);
        else stream << c;
    }
    stream << '"';
    return stream.str();
}
const std::pair<const char*, int Options::*> integer_fields[] = {
    {"fat_sdmmc_width", &Options::fat_sdmmc_width}, {"fat_sdmmc_slot", &Options::fat_sdmmc_slot},
    {"fat_sdmmc_clk", &Options::fat_sdmmc_clk}, {"fat_sdmmc_cmd", &Options::fat_sdmmc_cmd},
    {"fat_sdmmc_d0", &Options::fat_sdmmc_d0}, {"fat_sdmmc_d1", &Options::fat_sdmmc_d1},
    {"fat_sdmmc_d2", &Options::fat_sdmmc_d2}, {"fat_sdmmc_d3", &Options::fat_sdmmc_d3},
    {"fat_sdspi_host", &Options::fat_sdspi_host}, {"fat_sdspi_clk", &Options::fat_sdspi_clk},
    {"fat_sdspi_mosi", &Options::fat_sdspi_mosi}, {"fat_sdspi_miso", &Options::fat_sdspi_miso},
    {"fat_sdspi_cs", &Options::fat_sdspi_cs}};
std::string trim(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}
std::uint64_t number(std::string value)
{
    value = trim(value);
    std::uint64_t multiplier = 1, result = 0;
    if (!value.empty() && (value.back() == 'K' || value.back() == 'k')) { multiplier = 1024; value.pop_back(); }
    else if (!value.empty() && (value.back() == 'M' || value.back() == 'm')) { multiplier = 1048576; value.pop_back(); }
    const bool hex = value.rfind("0x", 0) == 0 || value.rfind("0X", 0) == 0;
    const char* begin = value.data() + (hex ? 2 : 0);
    const auto parsed = std::from_chars(begin, value.data() + value.size(), result, hex ? 16 : 10);
    if (begin == value.data() + value.size() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || result > 0x1000000 / multiplier)
        throw std::invalid_argument("Invalid or oversized number in the base partition table: " + value);
    return result * multiplier;
}
}

std::string fat_yaml(const Options& options)
{
    if (!options.fat_filesystem || options.fat_backend == FatStorage::LibraryOnly) return {};
    std::string value = "\nfat_filesystem:\n  backend: " + std::string(fat_storage_name(options.fat_backend)) + "\n  mount_path: " + quote(options.fat_mount_path) + "\n";
    if (options.fat_backend == FatStorage::InternalFlash) {
        value += "  partition_label: " + quote(options.fat_partition_label) + "\n  partition_size_kib: " + std::to_string(options.fat_partition_size_kib) + "\n";
        if (!options.fat_content_directory.empty()) value += "  content_directory: " + quote(fs::absolute(options.fat_content_directory).lexically_normal().generic_u8string()) + "\n";
        return value;
    }
    const bool mmc = options.fat_backend == FatStorage::Sdmmc;
    value += mmc ? "  sdmmc:\n" : "  sdspi:\n";
    for (const auto& field : integer_fields) {
        const std::string name = field.first;
        if (name.rfind(mmc ? "fat_sdmmc_" : "fat_sdspi_", 0) == 0)
            value += "    " + name.substr(10) + ": " + std::to_string(options.*field.second) + "\n";
    }
    return value;
}

std::string fat_metadata(const Options& options)
{
    std::string value = ",\n  \"fat_backend\": " + quote(fat_storage_name(options.fat_backend)) +
        ",\n  \"fat_mount_path\": " + quote(options.fat_mount_path) + ",\n  \"fat_partition_label\": " + quote(options.fat_partition_label) +
        ",\n  \"fat_partition_size_kib\": " + std::to_string(options.fat_partition_size_kib) +
        ",\n  \"fat_content_directory\": " + quote(options.fat_content_directory.empty() ? "" : fs::absolute(options.fat_content_directory).lexically_normal().generic_u8string());
    for (const auto& field : integer_fields) value += ",\n  " + quote(field.first) + ": " + std::to_string(options.*field.second);
    return value;
}

std::uint64_t content_fingerprint(const std::string& contents)
{
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : contents) { hash ^= c; hash *= 1099511628211ull; }
    return hash;
}

std::string fat_partition_table(const Options& options)
{
    if (!flash_storage(options)) return {};
    std::string contents;
    if (options.profile == Profile::Full) {
        const auto path = options.source_root / (advance7_display(options) ? "partitions.crowpanel-advance7.csv" :
            options.board == Board::CrowPanelP4 ? "partitions.crowpanel.csv" : "partitions.ngram.csv");
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::invalid_argument("Cannot read base partition table: " + path.u8string());
        contents.assign(std::istreambuf_iterator<char>(input), {});
    } else {
        contents = "# SDK single-app layout, retained at its original offsets.\nnvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,0x100000\n";
    }
    struct Region { std::uint64_t offset, end; };
    std::vector<Region> regions;
    std::set<std::string> labels;
    std::istringstream input(contents);
    std::uint64_t cursor = 0x9000, highest = cursor;
    bool application = false;
    const bool service_layout=options.ota_manager || (options.diagnostics && options.diagnostics_core_dump);
    const auto flash_mib=service_layout ? (options.ota_flash_capacity_mib ? options.ota_flash_capacity_mib : (options.board==Board::CrowPanelP4 || advance7_display(options) ? 16u:4u)) :
        (options.board == Board::CrowPanelP4 || advance7_display(options) ? 16u : options.profile == Profile::Full ? 4u : 2u);
    const std::uint64_t capacity = flash_mib * std::uint64_t{1048576};
    for (std::string line; std::getline(input, line);) {
        line = trim(line.substr(0, line.find('#')));
        if (line.empty()) continue;
        std::vector<std::string> fields;
        std::istringstream row(line);
        for (std::string field; std::getline(row, field, ',');) fields.push_back(trim(field));
        if (fields.size() < 5 || fields.size() > 6 || fields[0].empty() || !labels.insert(fields[0]).second)
            throw std::invalid_argument("Invalid or duplicate entry in the base partition table.");
        if (fields[0] == options.fat_partition_label) throw std::invalid_argument("The FAT partition label already exists in the base partition table; select a different label.");
        const bool app = fields[1] == "app" || (fields[1] != "data" && number(fields[1]) == 0);
        application |= app;
        const std::uint64_t alignment = app ? 0x10000 : 0x1000;
        const auto offset = fields[3].empty() ? (cursor + alignment - 1) / alignment * alignment : number(fields[3]);
        const auto size = number(fields[4]);
        if (offset < 0x9000 || offset % alignment || !size || size % 0x1000 || offset + size > capacity)
            throw std::invalid_argument("The base partition table has an invalid alignment or exceeds the configured flash size.");
        for (const auto& region : regions) if (offset < region.end && offset + size > region.offset)
            throw std::invalid_argument("The base partition table contains overlapping partitions.");
        regions.push_back({offset, offset + size});
        cursor = offset + size;
        highest = std::max(highest, cursor);
    }
    if (!application) throw std::invalid_argument("The base partition table has no application partition.");
    const auto offset = (highest + 0xfff) & ~std::uint64_t{0xfff};
    const auto size = static_cast<std::uint64_t>(options.fat_partition_size_kib) * 1024;
    if (offset + size > capacity) throw std::invalid_argument("The requested FAT partition does not fit the configured " + std::to_string(capacity / 1048576) + " MiB flash while retaining existing partitions. Reduce the FAT size.");
    if (!contents.empty() && contents.back() != '\n') contents += '\n';
    std::ostringstream partition;
    partition << "\n# ESPOS Project Creator managed FAT partition.\n" << options.fat_partition_label << ",data,fat,0x" << std::hex << offset << ",0x" << size << "\n";
    return contents + partition.str();
}
} // namespace detail
} // namespace espos::creator

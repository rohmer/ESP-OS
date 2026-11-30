#include "FatConfiguration.h"
#include "FatStorageTargets.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
template<class F> void fails(F action) { bool failed = false; try { action(); } catch (const std::exception&) { failed = true; } check(failed, "Invalid partition table accepted"); }
void valid(const Options& options) { const auto error = validate_fat_configuration(options); if (!error.empty()) throw std::runtime_error(error); }
void invalid(const Options& options) { check(!validate_fat_configuration(options).empty(), "Invalid FAT configuration accepted"); }

void validation()
{
    Options options;
    check(options.fat_backend == FatStorage::LibraryOnly, "Legacy storage default changed");
    options.fat_filesystem = true;
    valid(options);
    for (const auto mode : {FatStorage::LibraryOnly, FatStorage::InternalFlash, FatStorage::Sdmmc, FatStorage::Sdspi})
        check(fat_storage_for_name(fat_storage_name(mode)) == mode, "Backend round trip failed");
    options.fat_backend = FatStorage::InternalFlash;
    valid(options);
    for (const auto* path : {"/", "fat", "/fat/", "/fat//sub", "/fat/../sub", "/fat/./sub", "/fat\\sub", "/abcdefghijklmn", "/fat\n"}) {
        options.fat_mount_path = path; invalid(options);
    }
    options.fat_mount_path = "/abcdefghijkl"; valid(options);
    options.fat_mount_path = "/fat";
    for (const auto* label : {"", "bad,label", "bad#label", "bad label", "-bad", "abcdefghijklmnopq"}) {
        options.fat_partition_label = label; invalid(options);
    }
    options.fat_partition_label = "abcdefghijklmnop"; valid(options);
    for (const unsigned size : {0u, 60u, 65u, 16388u}) { options.fat_partition_size_kib = size; invalid(options); }
    options.fat_partition_size_kib = 64; valid(options);
    options.fat_content_directory = fs::temp_directory_path() / "espos-missing-fat-content-directory-test";
    invalid(options);
    options.fat_content_directory.clear();
    options.fat_backend = FatStorage::Sdmmc;
    options.fat_sdmmc_clk = 4; options.fat_sdmmc_cmd = 5; options.fat_sdmmc_d0 = 6;
    valid(options);
    options.fat_sdmmc_cmd = 4; invalid(options);
    options.fat_sdmmc_cmd = 5; options.fat_sdmmc_d0 = 27; invalid(options);
    options.fat_sdmmc_d0 = 6; options.fat_sdmmc_width = 4; invalid(options);
    options.fat_sdmmc_d1 = 7; options.fat_sdmmc_d2 = 8; options.fat_sdmmc_d3 = 9; valid(options);
    options.board = Board::GenericC3; invalid(options);
    options.board = Board::GenericEsp32;
    options.fat_sdmmc_width = 1;
    options.fat_sdmmc_clk = 14; options.fat_sdmmc_cmd = 15; options.fat_sdmmc_d0 = 2; valid(options);
    options.fat_sdmmc_clk = 13; invalid(options);
    options.fat_sdmmc_clk = 6; options.fat_sdmmc_cmd = 11; options.fat_sdmmc_d0 = 7;
    options.fat_sdmmc_slot = 0; invalid(options);
    options.fat_backend = FatStorage::Sdspi;
    options.fat_sdspi_clk = 18; options.fat_sdspi_mosi = 23; options.fat_sdspi_miso = 34; options.fat_sdspi_cs = 5;
    valid(options);
    options.fat_sdspi_cs = 34; invalid(options);
    options.board = Board::GenericC3;
    options.fat_sdspi_clk = 4; options.fat_sdspi_mosi = 5; options.fat_sdspi_miso = 6; options.fat_sdspi_cs = 7;
    valid(options);
    options.fat_sdspi_host = 3; invalid(options);
    options.fat_filesystem = false; valid(options);
    for (const auto& target : supported_targets()) check(fat_targets::find(target.id), "Target capability table missing processor");
}

void partition_layouts()
{
    const auto parent = fs::canonical(fs::temp_directory_path());
    const auto path = parent / (".espos-fat-layout-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(path), "Fixture not new");
    struct Cleanup { fs::path path, parent; ~Cleanup() { try { if (fs::weakly_canonical(path).parent_path() == parent && path.filename().u8string().rfind(".espos-fat-layout-tests-", 0) == 0) fs::remove_all(path); } catch (...) {} } } cleanup{path, parent};
    Options options;
    options.source_root = path;
    options.fat_filesystem = true;
    options.fat_backend = FatStorage::InternalFlash;
    auto csv = detail::fat_partition_table(options);
    check(csv.find("storage,data,fat,0x110000,0x80000") != std::string::npos, "Minimal partition offset/size incorrect");
    options.fat_partition_size_kib = 960;
    check(detail::fat_partition_table(options).find("0xf0000") != std::string::npos, "Exact flash capacity should fit");
    options.fat_partition_size_kib = 964; fails([&] { detail::fat_partition_table(options); });
    options.profile = Profile::Full;
    options.fat_partition_size_kib = 512;
    const auto put = [&](const std::string& text) { std::ofstream output(path / "partitions.ngram.csv", std::ios::binary); output << text; };
    const std::string base = "# original\nnvs,data,nvs,0x9000,24K\nphy_init,data,phy,,4K\nfactory,app,factory,,1M\nngram,data,0x40,0x110000,128K,readonly\n";
    put(base);
    csv = detail::fat_partition_table(options);
    check(csv.rfind(base, 0) == 0 && csv.find("storage,data,fat,0x130000,0x80000") != std::string::npos, "Full layout was moved or replaced");
    put(base + "overlap,data,0x41,0x120000,4K\n"); fails([&] { detail::fat_partition_table(options); });
    put(base + "storage,data,fat,0x130000,64K\n"); fails([&] { detail::fat_partition_table(options); });
    put("factory,app,factory,0x11000,1M\n"); fails([&] { detail::fat_partition_table(options); });
    put("factory,0x0,factory,0x11000,1M\n"); fails([&] { detail::fat_partition_table(options); });
    put("factory,app,factory,0x10000,4M\n"); fails([&] { detail::fat_partition_table(options); });
    put("factory,app,factory,0x10000,3M\nngram,data,0x40,0x310000,128K,readonly\n");
    options.fat_partition_size_kib = 832;
    check(detail::fat_partition_table(options).find("storage,data,fat,0x330000,0xd0000") != std::string::npos,
          "Full 4 MiB flash capacity should fit the 3 MiB app, n-gram and exact remaining FAT space");
    options.fat_partition_size_kib = 836; fails([&] { detail::fat_partition_table(options); });
    put("# empty\n"); fails([&] { detail::fat_partition_table(options); });
    options.profile = Profile::Minimal; options.board = Board::CrowPanelP4;
    options.fat_partition_size_kib = 8192;
    check(detail::fat_partition_table(options).find("0x800000") != std::string::npos, "P4 16 MiB capacity was not used");
    options.fat_backend = FatStorage::Sdspi;
    check(detail::fat_partition_table(options).empty(), "SD card must not allocate flash partition");
}
}

int main()
{
    try { validation(); partition_layouts(); std::cout << "FAT storage validation and partition layout checks passed.\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

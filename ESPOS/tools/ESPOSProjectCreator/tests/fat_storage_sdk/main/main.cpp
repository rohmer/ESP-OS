#include "espos_fat_storage.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace storage = espos::fat::configured;
namespace {
constexpr char payload[] = "ESP-OS generated FAT storage survives remount and reboot.\n";
constexpr char proofPath[] = "/fat/proof.txt";

[[noreturn]] void fail(const char* operation, int result) {
    std::printf("FAT_STORAGE_FAILED: %s result=%d\n", operation, result);
    std::fflush(stdout);
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
void check(bool success, const char* operation, int result = -1) {
    if (!success) fail(operation, result);
}
void ok(esp_err_t result, const char* operation) { check(result == ESP_OK, operation, result); }
void readProof() {
    FILE* file = std::fopen(proofPath, "rb");
    check(file != nullptr, "open proof for read");
    char text[sizeof(payload)]{};
    const auto bytes = std::fread(text, 1, sizeof(text), file);
    const auto readError = std::ferror(file);
    const auto closed = std::fclose(file);
    check(bytes == sizeof(payload) - 1 && readError == 0 && closed == 0 &&
          std::memcmp(text, payload, sizeof(payload) - 1) == 0, "verify proof contents");
}
void report(const char* message) { std::puts(message); std::fflush(stdout); }
#ifdef FAT_STORAGE_SEEDED
void readSeed(const char* path, const char* expected) {
    FILE* file = std::fopen(path, "rb");
    check(file != nullptr, "open image seed file");
    char text[128]{};
    const auto bytes = std::fread(text, 1, sizeof(text), file);
    const auto readError = std::ferror(file);
    const auto closed = std::fclose(file);
    check(bytes == std::strlen(expected) && readError == 0 && closed == 0 &&
          std::memcmp(text, expected, bytes) == 0, "verify image seed file");
}
#endif
} // namespace

extern "C" void app_main() {
    report("FAT_STORAGE_APPLICATION_ENTERED");
    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
        ESP_PARTITION_SUBTYPE_DATA_FAT, storage::partitionLabel);
    check(partition != nullptr, "find configured FAT partition");
    if (partition->size != storage::partitionSizeBytes) {
        check(!storage::volume().mounted(), "startup mismatch keeps volume unmounted");
        check(storage::mount(false) == ESP_ERR_INVALID_SIZE, "reject mismatched partition");
        check(storage::mount(true) == ESP_ERR_INVALID_SIZE, "reject mismatch before format opt-in");
        check(!storage::volume().mounted(), "mismatch does not claim volume");
        report("FAT_STORAGE_MISMATCH_REJECTED");
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    check(partition->size == 512u * 1024u, "exact 512 KiB fixture partition");
#ifdef FAT_STORAGE_SEEDED
    // The first file open happens without any application mount call. The
    // generated startup wrapper must have mounted uploaded content already.
    readSeed("/fat/SEED.TXT", "This file was packed on the host, not created by firmware.\n");
    readSeed("/fat/CONFIG/Long file name.txt", "Nested seed directory is present.\n");
    check(storage::volume().mounted(), "FAT image mounted before app_main");
    report("FAT_STORAGE_AUTOMOUNT_READY");
    ok(storage::unmount(), "unmount seeded image");
    ok(storage::mount(false), "remount seeded image without formatting");
    readSeed("/fat/SEED.TXT", "This file was packed on the host, not created by firmware.\n");
    readSeed("/fat/CONFIG/Long file name.txt", "Nested seed directory is present.\n");
    ok(storage::unmount(), "unmount seeded image after remount");
    report("FAT_STORAGE_SEEDED_IMAGE_PASS");
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
#endif
    if (storage::volume().mounted()) {
        // The first boot created this file, then esp_restart() restarted the CPU.
        report("FAT_STORAGE_AUTOMOUNT_READY");
        readProof();
        ok(storage::unmount(), "unmount after reboot proof");
        report("FAT_STORAGE_REBOOT_PASS");
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    check(!storage::volume().mounted(), "failed startup mount keeps blank volume unmounted");
    report("FAT_STORAGE_BLANK_REJECTED");
    // Destructive formatting is explicit and limited to this test-owned QEMU image.
    ok(storage::mount(true), "explicit blank-image format and mount");
    check(storage::volume().mounted(), "inspect mounted volume");
    check(storage::volume().backend() == espos::fat::Backend::Flash, "flash backend");
    check(storage::mount() == ESP_ERR_INVALID_STATE, "reject duplicate mount");
    FILE* file = std::fopen(proofPath, "wb");
    check(file != nullptr, "open proof for write");
    check(std::fwrite(payload, 1, sizeof(payload) - 1, file) == sizeof(payload) - 1, "write proof");
    check(std::fflush(file) == 0, "flush proof");
    check(::fsync(::fileno(file)) == 0, "sync proof");
    check(std::fclose(file) == 0, "close proof");
    ok(storage::unmount(), "unmount after write");
    check(!storage::volume().mounted(), "inspect unmounted volume");
    ok(storage::mount(false), "remount without formatting");
    readProof();
    ok(storage::unmount(), "unmount before reboot");
    report("FAT_STORAGE_INITIAL_PASS");
    esp_restart();
}

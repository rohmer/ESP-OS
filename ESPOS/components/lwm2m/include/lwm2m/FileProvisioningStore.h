#pragma once
#include "ProvisioningStore.h"

namespace lwm2m {
// Native host adapter for explicit application-selected paths. Parent directory
// must already exist. A same-directory, exclusively-created temporary file is
// flushed before atomic replacement; POSIX also flushes the directory. The
// stored record contains the PSK: use protected filesystem storage and access
// permissions. CRC is not encryption. Never share one path between writers.
class FileProvisioningStore final : public ProvisioningStore {
public:
    FileProvisioningStore() noexcept = default;
    ~FileProvisioningStore() override;
    FileProvisioningStore(const FileProvisioningStore&) = delete;
    FileProvisioningStore& operator=(const FileProvisioningStore&) = delete;
    [[nodiscard]] Result open(std::string_view path) noexcept;
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return path_[0] != 0; }
    [[nodiscard]] Result load(ProvisionedServer& output) noexcept override;
    [[nodiscard]] Result commit(const ProvisionedServer& server) noexcept override;
private:
    std::array<char, 1024> path_{};
};
} // namespace lwm2m

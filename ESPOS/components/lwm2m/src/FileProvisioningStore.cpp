#include "lwm2m/FileProvisioningStore.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace lwm2m {
namespace {
std::atomic<unsigned> sequence{0};
struct SecretBlob {
    std::array<std::uint8_t, ProvisioningMaxBytes> value{};
    ~SecretBlob() { volatile std::uint8_t* data = value.data(); for (auto& byte : value) { (void)byte; *data++ = 0; } }
};
Result ioFailure() noexcept { return Result::failure(Status::TransportError, "file provisioning operation failed"); }
Result missing() noexcept { return Result::failure(Status::NotReady, "no provisioned server is stored"); }
Result malformed() noexcept { return Result::failure(Status::Malformed, "invalid provisioning file size"); }
#if defined(_WIN32)
bool wide(const char* input, std::array<wchar_t, 1024>& output) noexcept {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input, -1, output.data(), static_cast<int>(output.size())) != 0;
}
#endif
}

FileProvisioningStore::~FileProvisioningStore() { close(); }
Result FileProvisioningStore::open(std::string_view path) noexcept {
    if (isOpen()) return Result::failure(Status::Busy, "file provisioning store is already open");
    if (path.empty() || path.size() > 960 || !path.data() || path.find('\0') != std::string_view::npos ||
        path.back() == '/' || path.back() == '\\') return Result::failure(Status::InvalidArgument, "invalid provisioning file path");
    std::memcpy(path_.data(), path.data(), path.size());
    path_[path.size()] = 0;
#if defined(_WIN32)
    std::array<wchar_t, 1024> checked{};
    if (!wide(path_.data(), checked)) { close(); return Result::failure(Status::InvalidArgument, "file path is not UTF-8"); }
#endif
    return Result::success();
}
void FileProvisioningStore::close() noexcept { path_.fill(0); }
Result FileProvisioningStore::load(ProvisionedServer& output) noexcept {
    output.clear();
    if (!isOpen()) return Result::failure(Status::InvalidArgument, "file provisioning store is closed");
    SecretBlob blob;
    std::size_t size = 0;
#if defined(_WIN32)
    std::array<wchar_t, 1024> path{};
    if (!wide(path_.data(), path)) return ioFailure();
    HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ? missing() : ioFailure();
    }
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length)) { CloseHandle(file); return ioFailure(); }
    if (length.QuadPart <= 0 || length.QuadPart > static_cast<LONGLONG>(blob.value.size())) { CloseHandle(file); return malformed(); }
    DWORD read = 0;
    const bool success = ReadFile(file, blob.value.data(), static_cast<DWORD>(length.QuadPart), &read, nullptr) != 0;
    CloseHandle(file);
    if (!success || read != static_cast<DWORD>(length.QuadPart)) return ioFailure();
    size = read;
#else
    const int file = ::open(path_.data(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0) {
        if (errno != ENOENT) return ioFailure();
        std::array<char, 1024> parent{};
        const char* slash = std::strrchr(path_.data(), '/');
        if (!slash) std::memcpy(parent.data(), ".", 2);
        else if (slash == path_.data()) std::memcpy(parent.data(), "/", 2);
        else std::memcpy(parent.data(), path_.data(), static_cast<std::size_t>(slash - path_.data()));
        struct stat directory{};
        return ::stat(parent.data(), &directory) == 0 && S_ISDIR(directory.st_mode) ? missing() : ioFailure();
    }
    struct stat info{};
    if (fstat(file, &info)) { (void)::close(file); return ioFailure(); }
    if (!S_ISREG(info.st_mode) || info.st_size <= 0 || static_cast<std::uint64_t>(info.st_size) > blob.value.size()) {
        (void)::close(file); return malformed();
    }
    size = static_cast<std::size_t>(info.st_size);
    std::size_t offset = 0;
    while (offset < size) {
        const auto count = ::read(file, blob.value.data() + offset, size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { (void)::close(file); return ioFailure(); }
        offset += static_cast<std::size_t>(count);
    }
    if (::close(file)) return ioFailure();
#endif
    return decodeProvisioning(Bytes{blob.value.data(), size}, output);
}
Result FileProvisioningStore::commit(const ProvisionedServer& server) noexcept {
    if (!isOpen()) return Result::failure(Status::InvalidArgument, "file provisioning store is closed");
    SecretBlob blob;
    std::size_t size = 0;
    const auto encoded = encodeProvisioning(server, blob.value, size);
    if (!encoded) return encoded;
    std::array<char, 1024> temporary{};
#if defined(_WIN32)
    const auto process = static_cast<unsigned>(GetCurrentProcessId());
#else
    const auto process = static_cast<unsigned>(getpid());
#endif
    const auto length = std::snprintf(temporary.data(), temporary.size(), "%s.pending-%u-%u", path_.data(), process, sequence.fetch_add(1));
    if (length < 0 || static_cast<std::size_t>(length) >= temporary.size()) return ioFailure();
#if defined(_WIN32)
    std::array<wchar_t, 1024> path{}, pending{};
    if (!wide(path_.data(), path) || !wide(temporary.data(), pending)) return ioFailure();
    HANDLE file = CreateFileW(pending.data(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return ioFailure();
    DWORD written = 0;
    const bool wrote = WriteFile(file, blob.value.data(), static_cast<DWORD>(size), &written, nullptr) != 0 && written == size;
    const bool flushed = wrote && FlushFileBuffers(file) != 0;
    const bool closed = CloseHandle(file) != 0;
    if (!flushed || !closed) { DeleteFileW(pending.data()); return ioFailure(); }
    if (!MoveFileExW(pending.data(), path.data(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(pending.data());
        return Result::failure(Status::SessionLost, "file provisioning publication failed; inspect stored state explicitly");
    }
    return Result::success();
#else
    std::array<char, 1024> parent{};
    const char* slash = std::strrchr(path_.data(), '/');
    if (!slash) std::memcpy(parent.data(), ".", 2);
    else if (slash == path_.data()) std::memcpy(parent.data(), "/", 2);
    else std::memcpy(parent.data(), path_.data(), static_cast<std::size_t>(slash - path_.data()));
    const int directory = ::open(parent.data(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) return ioFailure();
    const int file = ::open(temporary.data(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (file < 0) { (void)::close(directory); return ioFailure(); }
    std::size_t offset = 0;
    while (offset < size) {
        const auto count = ::write(file, blob.value.data() + offset, size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { (void)::close(file); (void)::unlink(temporary.data()); (void)::close(directory); return ioFailure(); }
        offset += static_cast<std::size_t>(count);
    }
    const bool flushed = fsync(file) == 0;
    const bool closed = ::close(file) == 0;
    if (!flushed || !closed) { (void)::unlink(temporary.data()); (void)::close(directory); return ioFailure(); }
    if (::rename(temporary.data(), path_.data())) { (void)::unlink(temporary.data()); (void)::close(directory); return ioFailure(); }
    const bool durable = fsync(directory) == 0;
    (void)::close(directory);
    return durable ? Result::success() :
        Result::failure(Status::SessionLost, "file provisioning committed; directory durability is indeterminate");
#endif
}
} // namespace lwm2m

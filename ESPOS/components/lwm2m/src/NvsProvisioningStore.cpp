#include "lwm2m/NvsProvisioningStore.h"
#include <array>
#include <cstring>
#include <nvs.h>

namespace lwm2m {
namespace {
struct SecretBlob {
    std::array<std::uint8_t, ProvisioningMaxBytes> value{};
    ~SecretBlob() {
        volatile std::uint8_t* data = value.data();
        for (std::size_t i = 0; i < value.size(); ++i) data[i] = 0;
    }
};
const char* slot(std::uint8_t active) noexcept { return active == 0 ? "slot0" : "slot1"; }
Result ioFailure() noexcept { return Result::failure(Status::TransportError, "NVS provisioning operation failed"); }
bool copyName(std::string_view value, char* output, std::size_t capacity) noexcept {
    if (value.empty() || value.size() >= capacity || !value.data() || value.find('\0') != std::string_view::npos) return false;
    std::memcpy(output, value.data(), value.size()); output[value.size()] = 0;
    return true;
}
} // namespace

NvsProvisioningStore::~NvsProvisioningStore() { close(); }
Result NvsProvisioningStore::open(std::string_view nameSpace, std::string_view partition) noexcept {
    if (opened_) return Result::failure(Status::Busy, "NVS provisioning store is already open");
    char label[17]{}, ns[16]{};
    if (!copyName(nameSpace, ns, sizeof(ns)) || !copyName(partition, label, sizeof(label)))
        return Result::failure(Status::InvalidArgument, "invalid NVS namespace or partition label");
    nvs_handle_t handle{};
    const auto result = nvs_open_from_partition(label, ns, NVS_READWRITE, &handle);
    if (result != ESP_OK) return ioFailure();
    static_assert(sizeof(handle) <= sizeof(handle_));
    handle_ = handle; opened_ = true;
    return Result::success();
}
void NvsProvisioningStore::close() noexcept {
    if (opened_) nvs_close(static_cast<nvs_handle_t>(handle_));
    handle_ = 0; opened_ = false;
}
Result NvsProvisioningStore::load(ProvisionedServer& output) noexcept {
    output.clear();
    if (!opened_) return Result::failure(Status::InvalidArgument, "NVS provisioning store is closed");
    std::uint8_t active = 0;
    auto status = nvs_get_u8(static_cast<nvs_handle_t>(handle_), "active", &active);
    if (status == ESP_ERR_NVS_NOT_FOUND) return Result::failure(Status::NotReady, "no provisioned server is stored");
    if (status != ESP_OK) return ioFailure();
    if (active > 1) return Result::failure(Status::Malformed, "invalid NVS provisioning selector");
    std::size_t size = 0;
    status = nvs_get_blob(static_cast<nvs_handle_t>(handle_), slot(active), nullptr, &size);
    if (status != ESP_OK) return status == ESP_ERR_NVS_NOT_FOUND
        ? Result::failure(Status::Malformed, "NVS provisioning selector has no record") : ioFailure();
    if (!size || size > ProvisioningMaxBytes) return Result::failure(Status::Malformed, "invalid NVS provisioning blob size");
    SecretBlob blob;
    status = nvs_get_blob(static_cast<nvs_handle_t>(handle_), slot(active), blob.value.data(), &size);
    if (status != ESP_OK) return ioFailure();
    return decodeProvisioning(Bytes{blob.value.data(), size}, output);
}
Result NvsProvisioningStore::commit(const ProvisionedServer& server) noexcept {
    if (!opened_) return Result::failure(Status::InvalidArgument, "NVS provisioning store is closed");
    SecretBlob blob;
    std::size_t size = 0;
    const auto encoded = encodeProvisioning(server, blob.value, size);
    if (!encoded) return encoded;
    const auto handle = static_cast<nvs_handle_t>(handle_);
    std::uint8_t previous = 0;
    auto status = nvs_get_u8(handle, "active", &previous);
    const bool existed = status == ESP_OK;
    if (status != ESP_OK && status != ESP_ERR_NVS_NOT_FOUND) return ioFailure();
    if (existed && previous > 1) return Result::failure(Status::Malformed, "invalid NVS provisioning selector");
    const auto next = static_cast<std::uint8_t>(existed ? 1u - previous : 0u);
    status = nvs_set_blob(handle, slot(next), blob.value.data(), size);
    if (status == ESP_OK) status = nvs_commit(handle);
    if (status != ESP_OK) return ioFailure(); // Selector and old slot were not touched.
    status = nvs_set_u8(handle, "active", next);
    if (status == ESP_OK) status = nvs_commit(handle);
    if (status == ESP_OK) return Result::success();
    // A provider can report a failure after accepting a selector write. Attempt
    // restoration; if restoration itself fails the durable outcome is unknown.
    auto rollback = existed ? nvs_set_u8(handle, "active", previous) : nvs_erase_key(handle, "active");
    if (rollback == ESP_ERR_NVS_NOT_FOUND && !existed) rollback = ESP_OK;
    if (rollback == ESP_OK) rollback = nvs_commit(handle);
    return rollback == ESP_OK ? ioFailure() :
        Result::failure(Status::SessionLost, "NVS provisioning commit outcome is indeterminate");
}
} // namespace lwm2m

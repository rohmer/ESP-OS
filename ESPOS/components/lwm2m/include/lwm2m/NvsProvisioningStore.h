#pragma once
#include "ProvisioningStore.h"

namespace lwm2m {
// ESP-IDF NVS adapter. The application initializes its selected NVS partition
// (including NVS/flash encryption policy) before open(). This class never erases
// NVS, creates encryption keys, or initializes a partition automatically.
// Two slots retain the previous complete record while preparing the next;
// an NVS selector publishes the new slot. Use a dedicated namespace and one
// serialized owner. Stored credentials require encrypted NVS/flash at rest.
class NvsProvisioningStore final : public ProvisioningStore {
public:
    NvsProvisioningStore() noexcept = default;
    ~NvsProvisioningStore() override;
    NvsProvisioningStore(const NvsProvisioningStore&) = delete;
    NvsProvisioningStore& operator=(const NvsProvisioningStore&) = delete;
    [[nodiscard]] Result open(std::string_view nameSpace = "lwm2m",
        std::string_view partition = "nvs") noexcept;
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return opened_; }
    [[nodiscard]] Result load(ProvisionedServer& output) noexcept override;
    [[nodiscard]] Result commit(const ProvisionedServer& server) noexcept override;
private:
    std::uint32_t handle_{0};
    bool opened_{false};
};
} // namespace lwm2m

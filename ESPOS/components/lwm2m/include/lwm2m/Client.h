#pragma once
#include "Resource.h"
#include "Transport.h"
#include "Security.h"
#include <Grasp.h>

namespace lwm2m {
class ProvisioningStore;
struct DeviceInfo {
    std::string_view manufacturer{"ESP-OS"};
    std::string_view model{"ESP32"};
    std::string_view serialNumber{"unspecified"};
    std::string_view firmwareVersion{"0.1.0"};
    ExecuteHandler reboot{nullptr};
    void* context{nullptr};
};
struct Config {
    std::string_view endpointName{};
    // Numeric or DNS authority for the Security object. Endpoint supplied to
    // configure() is authoritative for actual I/O; application resolves DNS.
    std::string_view serverUri{};
    std::uint16_t shortServerId{1};
    std::uint16_t securityInstanceId{0};
    std::uint16_t serverInstanceId{0};
    std::uint32_t lifetimeSeconds{300};
    bool allowInsecure{false}; // explicit NoSec acknowledgement; no DTLS downgrade
    SecurityConfig security{};
    std::uint32_t handshakeTimeoutMs{10000};
    std::uint32_t bootstrapTimeoutMs{60000};
    std::uint32_t bootstrapHandoffDelayMs{2500};
    std::size_t maxPacketBytes{2048};
    std::size_t maxValueBytes{1024};
    std::size_t maxResources{32};
    // Retain each CON/NON request identity for the RFC 7252 247-second exchange
    // lifetime. Full: CON gets 5.03, NON is dropped, before invoking callbacks.
    std::size_t duplicateCacheEntries{8};
    std::size_t memoryBudgetBytes{64 * 1024};
    std::size_t maxAllocationBlocks{256};
    std::uint32_t sendTimeoutMs{1000};
    std::uint16_t maxDatagramsPerPoll{16};
    grasp::Placement placement{grasp::Placement::PreferExternal};
    DeviceInfo device{};
};

// One serialized owner per client/socket. All vendor engine entries are also
// globally serialized, so calls on another client may return Busy. Never
// destroy any client from a resource callback. No background task is created.
class Client {
public:
    Client() noexcept = default;
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(Client&&) = delete;

    [[nodiscard]] Result configure(DatagramTransport& transport, const Endpoint& server,
        const Config& config, std::span<const Resource> resources = {}) noexcept;
    // Config identifies the pinned bootstrap server and its credentials. Provisioning is
    // staged until a valid Finish is durably committed. poll() then connects to
    // the provisioned management server. No automatic plaintext fallback.
    [[nodiscard]] Result configureBootstrap(DatagramTransport& transport, const Endpoint& bootstrapServer,
        const Config& config, ProvisioningStore& store, std::span<const Resource> resources = {}) noexcept;
    // Restore and authenticate a committed management profile. NotReady means
    // an empty store; corruption/authentication failure never starts bootstrap.
    [[nodiscard]] Result restore(DatagramTransport& transport, const Config& baseConfig,
        ProvisioningStore& store, std::span<const Resource> resources = {}) noexcept;
    // Starts registration on the first poll. Bootstrap handoff can perform one
    // handshake bounded by handshakeTimeoutMs, outside the engine gate.
    // An idle poll succeeds; state()
    // distinguishes a pending registration from an acknowledged registration.
    [[nodiscard]] Result poll(std::uint32_t timeoutMs = 0) noexcept;
    // Both methods queue asynchronous protocol work; poll drives acknowledgements.
    [[nodiscard]] Result updateRegistration(bool withObjects = false) noexcept;
    [[nodiscard]] Result deregister() noexcept;
    [[nodiscard]] Result notify(Path path) noexcept;
    // Local teardown only: releases the managed DTLS session, sends no LwM2M
    // deregistration and never closes the borrowed raw transport/socket.
    [[nodiscard]] Result reset() noexcept;
    [[nodiscard]] State state() const noexcept;
    [[nodiscard]] bool configured() const noexcept;
    [[nodiscard]] bool registered() const noexcept;
    [[nodiscard]] Result lastResult() const noexcept;
    [[nodiscard]] MemoryUsage memoryUsage() const noexcept;
private:
    struct Impl;
    Impl* impl_{nullptr};
    Result result_{};
};
} // namespace lwm2m

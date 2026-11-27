#include "../../../../../examples/lwm2m/common/CounterModel.h"
#include <Lwm2m.h>
#include <lwm2m/NvsProvisioningStore.h>
#include "SecurityPeer.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

extern "C" int espos_dtls_ems_fault_check(void);

namespace {
unsigned checks = 0;
bool verify(bool value, unsigned line) {
    ++checks;
    if (!value) std::printf("LWM2M_FIRMWARE_FAILED line=%u checks=%u\n", line, checks);
    return value;
}
#define REQUIRE(value) do { if (!verify(static_cast<bool>(value), __LINE__)) return false; } while (0)

// A small independent literal CoAP peer. It uses no production or vendor codec
// to build replies and initializes no socket or network peripheral.
class Peer final : public lwm2m::DatagramTransport {
public:
    lwm2m::Endpoint endpoint{};
    std::array<std::uint8_t, 2048> incoming{};
    std::size_t incomingSize{0};
    std::array<std::uint8_t, 2048> response{};
    std::size_t responseSize{0};
    unsigned registrations{0}, updates{0}, deletions{0};

    Peer() {
        endpoint.port = 5683;
        endpoint.address[0] = 127;
        endpoint.address[3] = 1;
    }
    void clear() { incomingSize = responseSize = 0; registrations = updates = deletions = 0; }
    lwm2m::IoResult sendTo(lwm2m::Bytes bytes, const lwm2m::Endpoint& destination, std::uint32_t) noexcept override {
        if (!(destination == endpoint) || bytes.size() < 4) return {lwm2m::Status::TransportError, 0};
        const auto tokenLength = static_cast<std::size_t>(bytes[0] & 15);
        if (tokenLength > 8 || bytes.size() < 4 + tokenLength) return {lwm2m::Status::TransportError, 0};
        if (bytes[1] >= 64) {
            if (bytes.size() > response.size()) return {lwm2m::Status::MessageTooLarge, 0};
            std::memcpy(response.data(), bytes.data(), bytes.size());
            responseSize = bytes.size();
        } else if (bytes[1] == 2 || bytes[1] == 4) {
            // POST /rd is registration; POST /rd/fixture is update.
            bool hasLocation = false;
            for (std::size_t i = 4 + tokenLength; i + 7 <= bytes.size(); ++i)
                if (std::memcmp(bytes.data() + i, "fixture", 7) == 0) hasLocation = true;
            const bool deletion = bytes[1] == 4;
            const std::uint8_t code = deletion ? 66 : hasLocation ? 68 : 65;
            incoming[0] = static_cast<std::uint8_t>(0x60 | tokenLength);
            incoming[1] = code; incoming[2] = bytes[2]; incoming[3] = bytes[3];
            std::memcpy(incoming.data() + 4, bytes.data() + 4, tokenLength);
            incomingSize = 4 + tokenLength;
            if (code == 65) {
                const std::uint8_t location[]{0x82, 'r', 'd', 0x07, 'f', 'i', 'x', 't', 'u', 'r', 'e'};
                std::memcpy(incoming.data() + incomingSize, location, sizeof(location));
                incomingSize += sizeof(location);
                ++registrations;
            } else if (deletion) ++deletions;
            else ++updates;
        }
        return {lwm2m::Status::Ok, bytes.size()};
    }
    lwm2m::IoResult receive(lwm2m::MutableBytes bytes, lwm2m::Endpoint& source, std::uint32_t) noexcept override {
        if (incomingSize == 0) return {lwm2m::Status::Timeout, 0};
        if (incomingSize > bytes.size()) { incomingSize = 0; return {lwm2m::Status::MessageTooLarge, 0}; }
        const auto count = incomingSize;
        std::memcpy(bytes.data(), incoming.data(), count);
        incomingSize = 0; source = endpoint;
        return {lwm2m::Status::Ok, count};
    }
    void inject(lwm2m::Bytes bytes) {
        std::memcpy(incoming.data(), bytes.data(), bytes.size()); incomingSize = bytes.size(); responseSize = 0;
    }
    bool payload(std::string_view expected) const {
        for (std::size_t i = 4; i < responseSize; ++i)
            if (response[i] == 255) return responseSize - i - 1 == expected.size() &&
                std::memcmp(response.data() + i + 1, expected.data(), expected.size()) == 0;
        return expected.empty();
    }
};
Peer peer; // Packet storage is permanent, rather than consuming the task stack.
SecurityPeer securePeer;
constexpr std::array<std::uint8_t, 4> pskIdentity{'E', 0, 'S', 'P'};

lwm2m::ProvisionedServer profile(unsigned keySize) {
    lwm2m::ProvisionedServer record;
    constexpr std::string_view uri = "coaps://127.0.0.1:5684";
    std::memcpy(record.serverUri.data(), uri.data(), uri.size()); record.uriSize = static_cast<std::uint16_t>(uri.size());
    record.identitySize = pskIdentity.size(); std::copy(pskIdentity.begin(), pskIdentity.end(), record.identity.begin());
    record.keySize = static_cast<std::uint16_t>(keySize);
    for (unsigned i = 0; i < keySize; ++i) record.key[i] = static_cast<std::uint8_t>(i * 7 + 1);
    return record;
}
void secureApplication(lwm2m::Bytes input, lwm2m::MutableBytes output, std::size_t& written, void*) {
    (void)peer.sendTo(input, peer.endpoint, 0);
    written = peer.incomingSize;
    if (written <= output.size() && written) std::memcpy(output.data(), peer.incoming.data(), written);
    else if (written > output.size()) written = 0;
    peer.incomingSize = 0;
}
bool secureRestore(lwm2m::NvsProvisioningStore& store, const lwm2m::ProvisionedServer& record, bool print) {
    peer.clear();
    REQUIRE(securePeer.start(record.identityBytes(), record.keyBytes(), secureApplication, nullptr) == 0);
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::DtlsTransport transport;
    REQUIRE(transport.configure(securePeer));
    lwm2m::Config config;
    config.endpointName = "espos-secure-qemu";
    config.security.mode = lwm2m::SecurityMode::PreSharedKey;
    config.handshakeTimeoutMs = 2000;
    config.placement = grasp::Placement::Internal;
    lwm2m::Client client;
    const auto restored = client.restore(transport, config, store, resources);
    if (!restored) std::printf("LWM2M_DTLS_FAILURE status=%u tls=%d server=%d\n", static_cast<unsigned>(restored.status), transport.lastTlsError(), securePeer.error);
    REQUIRE(restored);
    REQUIRE(transport.connected());
    REQUIRE(transport.authenticatedFor(securePeer.endpoint, record.identityBytes(), record.keyBytes()));
    for (unsigned i = 0; !client.registered() && i < 10; ++i) REQUIRE(client.poll());
    REQUIRE(client.registered() && peer.registrations == 1);
    const std::uint8_t read[]{0x41, 1, 0, 201, 0x21, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'0', 0x60};
    REQUIRE(securePeer.request(read) == sizeof(read));
    REQUIRE(client.poll()); REQUIRE(peer.responseSize >= 4 && peer.response[1] == 69); REQUIRE(peer.payload("7"));
    const std::uint8_t write[]{0x41, 3, 0, 202, 0x22, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'0', 0x10, 0xff,'4','2'};
    REQUIRE(securePeer.request(write) == sizeof(write));
    REQUIRE(client.poll()); REQUIRE(peer.responseSize >= 4 && peer.response[1] == 68); REQUIRE(model.counter == 42);
    const std::uint8_t execute[]{0x41, 2, 0, 203, 0x23, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'2'};
    REQUIRE(securePeer.request(execute) == sizeof(execute));
    REQUIRE(client.poll()); REQUIRE(peer.responseSize >= 4 && peer.response[1] == 68); REQUIRE(model.counter == 43);
    REQUIRE(client.deregister());
    for (unsigned i = 0; client.state() != lwm2m::State::Stopped && i < 10; ++i) REQUIRE(client.poll());
    REQUIRE(client.state() == lwm2m::State::Stopped && peer.deletions == 1);
    REQUIRE(!securePeer.plaintextObserved && securePeer.applicationPackets >= 5 && securePeer.ciphertextPackets > 0);
    REQUIRE(client.reset()); transport.reset(); securePeer.stop();
    if (print) std::printf("LWM2M_DTLS_SDK_OK psk_bytes=%u encrypted_registration=1 typed_read_write_execute=1 ciphertext_packets=%u\n", record.keySize, securePeer.ciphertextPackets);
    return true;
}
bool rejectedSession(const lwm2m::ProvisionedServer& record) {
    REQUIRE(securePeer.start(record.identityBytes(), record.keyBytes(), secureApplication, nullptr) == 0);
    lwm2m::DtlsTransport rejected;
    REQUIRE(rejected.configure(securePeer));
    auto bad = record; bad.key[0] ^= 1;
    const auto failure = rejected.openSession(securePeer.endpoint, bad.security(), 500);
    REQUIRE(!failure && (failure.status == lwm2m::Status::AuthenticationFailed || failure.status == lwm2m::Status::Timeout));
    REQUIRE(!rejected.connected());
    REQUIRE(rejected.sendTo(lwm2m::bytes("plaintext"), securePeer.endpoint, 1).status == lwm2m::Status::NotReady);
    REQUIRE(!securePeer.plaintextObserved && securePeer.applicationPackets == 0);
    rejected.reset(); securePeer.stop();
    return true;
}
bool nvsAndSecurity() {
    REQUIRE(nvs_flash_init() == ESP_OK); // Preserve flash on any error; never erase it.
    lwm2m::NvsProvisioningStore store;
    REQUIRE(store.open("lwm2m_qa"));
    const auto small = profile(16);
    REQUIRE(store.commit(small)); store.close(); REQUIRE(store.open("lwm2m_qa"));
    lwm2m::ProvisionedServer loaded;
    REQUIRE(store.load(loaded)); REQUIRE(loaded.uri() == small.uri());
    REQUIRE(std::equal(loaded.keyBytes().begin(), loaded.keyBytes().end(), small.keyBytes().begin(), small.keyBytes().end()));
    auto invalid = small; invalid.keySize = 1;
    REQUIRE(!store.commit(invalid)); REQUIRE(store.load(loaded)); REQUIRE(loaded.keySize == 16);
    REQUIRE(secureRestore(store, small, true));
    const auto large = profile(64);
    REQUIRE(store.commit(large)); store.close(); REQUIRE(store.open("lwm2m_qa"));
    REQUIRE(store.load(loaded)); REQUIRE(loaded.keySize == 64);
    REQUIRE(secureRestore(store, large, true));
    REQUIRE(rejectedSession(large));
    const auto before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (unsigned i = 0; i < 3; ++i) {
        REQUIRE(secureRestore(store, large, false));
        REQUIRE(rejectedSession(large));
    }
    const auto after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    REQUIRE(before == after);
    std::printf("LWM2M_NVS_SDK_OK restart_restore=1 invalid_commit_preserves_previous=1 dtls_cycles=3 failed_dtls_cycles=3 heap_before=%u heap_after=%u wrong_psk_rejected=1\n", static_cast<unsigned>(before), static_cast<unsigned>(after));
    return true;
}

bool cycle(unsigned index) {
    peer.clear();
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::Config config;
    config.endpointName = "espos-qemu";
    config.serverUri = "coap://127.0.0.1:5683";
    config.allowInsecure = true;
    config.placement = grasp::Placement::Internal;
    lwm2m::Client client;
    REQUIRE(client.configure(peer, peer.endpoint, config, resources));
    for (unsigned i = 0; !client.registered() && i < 10; ++i) REQUIRE(client.poll());
    REQUIRE(client.registered());
    REQUIRE(peer.registrations == 1);
    // GET /10250/0/0 -> text integer.
    const std::uint8_t read[]{0x41, 1, 0, 101, 0x11, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'0', 0x60};
    peer.inject(read);
    REQUIRE(client.poll());
    REQUIRE(peer.responseSize >= 4 && peer.response[1] == 69);
    REQUIRE(peer.payload("7"));
    // PUT the same resource, Content-Format 0, text value 42.
    const std::uint8_t write[]{0x41, 3, 0, 102, 0x12, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'0', 0x10, 0xff,'4','2'};
    peer.inject(write);
    REQUIRE(client.poll());
    REQUIRE(peer.responseSize >= 4 && peer.response[1] == 68);
    REQUIRE(model.counter == 42);
    const std::uint8_t execute[]{0x41, 2, 0, 103, 0x13, 0xb5, '1','0','2','5','0', 0x01,'0', 0x01,'2'};
    peer.inject(execute);
    REQUIRE(client.poll());
    REQUIRE(peer.responseSize >= 4 && peer.response[1] == 68);
    REQUIRE(model.counter == 43 && model.executeCount == 1);
    REQUIRE(model.flushNotifications(client));
    REQUIRE(client.updateRegistration());
    for (unsigned i = 0; peer.updates == 0 && i < 10; ++i) REQUIRE(client.poll());
    REQUIRE(peer.updates >= 1);
    for (unsigned i = 0; i < 3; ++i) REQUIRE(client.poll());
    REQUIRE(client.deregister());
    for (unsigned i = 0; client.state() != lwm2m::State::Stopped && i < 10; ++i) REQUIRE(client.poll());
    REQUIRE(peer.deletions == 1);
    REQUIRE(client.state() == lwm2m::State::Stopped);
    const auto usage = client.memoryUsage();
    REQUIRE(usage.usedBytes <= config.memoryBudgetBytes && usage.peakBytes <= config.memoryBudgetBytes);
    REQUIRE(usage.allocationFailures == 0);
    REQUIRE(client.reset());
    REQUIRE(!client.configured());
    if (index == 0) std::printf("LWM2M_MEMORY peak_bytes=%u peak_blocks=%u\n",
        static_cast<unsigned>(usage.peakBytes), static_cast<unsigned>(usage.peakBlocks));
    return true;
}

bool run() {
    REQUIRE(espos_dtls_ems_fault_check() == 3);
    std::printf("LWM2M_DTLS_EMS_GUARD_OK failures=3 master_untouched=1\n");
    REQUIRE(nvsAndSecurity());
    // Warm up any SDK runtime internals before comparing repeated ownership.
    REQUIRE(cycle(0));
    const auto before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (unsigned index = 1; index <= 20; ++index) REQUIRE(cycle(index));
    const auto after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    REQUIRE(before == after);
    std::printf("LWM2M_PORT_GUARDS_OK cycles=20 heap_before=%u heap_after=%u stack_free=%u checks=%u\n",
        static_cast<unsigned>(before), static_cast<unsigned>(after),
        static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), checks);
    return true;
}
}

extern "C" void app_main() {
    if (run()) std::printf("LWM2M_FIRMWARE_DONE checks=%u\n", checks);
    else std::printf("LWM2M_FIRMWARE_FAILED checks=%u\n", checks);
    std::fflush(stdout);
}

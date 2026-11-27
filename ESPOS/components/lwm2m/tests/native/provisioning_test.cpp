#include <lwm2m/FileProvisioningStore.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) { std::fprintf(stderr, "LWM2M_PROVISIONING_FAILED line=%u checks=%u\n", line, checks); std::abort(); }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
lwm2m::ProvisionedServer sample() {
    lwm2m::ProvisionedServer value;
    constexpr std::string_view uri = "coaps://127.0.0.1:5684";
    std::memcpy(value.serverUri.data(), uri.data(), uri.size()); value.uriSize = static_cast<std::uint16_t>(uri.size());
    value.identitySize = 5; value.identity[0] = 0; value.identity[1] = 0xff; value.identity[2] = 'e'; value.identity[3] = 's'; value.identity[4] = 'p';
    value.keySize = 16;
    for (unsigned i = 0; i < value.keySize; ++i) value.key[i] = static_cast<std::uint8_t>(i * 7);
    return value;
}
bool equal(const lwm2m::ProvisionedServer& a, const lwm2m::ProvisionedServer& b) {
    return a.uri() == b.uri() && a.mode == b.mode && a.securityInstanceId == b.securityInstanceId &&
        a.serverInstanceId == b.serverInstanceId && a.shortServerId == b.shortServerId && a.lifetimeSeconds == b.lifetimeSeconds &&
        std::equal(a.identityBytes().begin(), a.identityBytes().end(), b.identityBytes().begin(), b.identityBytes().end()) &&
        std::equal(a.keyBytes().begin(), a.keyBytes().end(), b.keyBytes().begin(), b.keyBytes().end());
}
bool cleared(const lwm2m::ProvisionedServer& value) {
    return value.uriSize == 0 && value.identitySize == 0 && value.keySize == 0 &&
        std::all_of(value.serverUri.begin(), value.serverUri.end(), [](char c) { return c == 0; }) &&
        std::all_of(value.identity.begin(), value.identity.end(), [](std::uint8_t c) { return c == 0; }) &&
        std::all_of(value.key.begin(), value.key.end(), [](std::uint8_t c) { return c == 0; });
}
void repairChecksum(std::vector<std::uint8_t>& blob) {
    std::uint32_t result = ~std::uint32_t{0};
    for (std::size_t i = 0; i < blob.size(); ++i) {
        result ^= i >= 12 && i < 16 ? 0 : blob[i];
        for (unsigned bit = 0; bit < 8; ++bit) result = result & 1 ? (result >> 1) ^ 0xedb88320u : result >> 1;
    }
    result = ~result;
    for (unsigned i = 0; i < 4; ++i) blob[12 + i] = static_cast<std::uint8_t>(result >> (8 * i));
}
void uri(lwm2m::ProvisionedServer& server, std::string_view text) {
    server.serverUri.fill(0);
    CHECK(text.size() <= server.serverUri.size());
    std::memcpy(server.serverUri.data(), text.data(), text.size()); server.uriSize = static_cast<std::uint16_t>(text.size());
}
void codec() {
    const auto original = sample();
    CHECK(lwm2m::validateProvisionedServer(original));
    CHECK(original.security().identity.size() == 5 && original.security().key.size() == 16);
    std::array<std::uint8_t, lwm2m::ProvisioningMaxBytes> bytes{};
    std::size_t size = 1000;
    CHECK(lwm2m::encodeProvisioning(original, bytes, size));
    CHECK(size == std::size_t{32} + original.uriSize + original.identitySize + original.keySize);
    CHECK(std::memcmp(bytes.data(), "LWPS\1\0\x20\0", 8) == 0);
    CHECK(bytes[16] == 0 && bytes[17] == 0 && bytes[18] == 1 && bytes[20] == 0 && bytes[22] == 1);
    CHECK(bytes[24] == 44 && bytes[25] == 1 && bytes[30] == 5 && bytes[31] == 16);
    lwm2m::ProvisionedServer restored;
    restored.key.fill(0xaa);
    CHECK(lwm2m::decodeProvisioning({bytes.data(), size}, restored));
    CHECK(equal(original, restored));
    CHECK(std::all_of(restored.key.begin() + restored.keySize, restored.key.end(), [](std::uint8_t c) { return c == 0; }));
    const auto canonical = std::vector<std::uint8_t>(bytes.begin(), bytes.begin() + size);
    for (std::size_t capacity = 0; capacity < size; ++capacity) {
        std::array<std::uint8_t, lwm2m::ProvisioningMaxBytes> output;
        output.fill(0xa5); size_t written = 99;
        CHECK(!lwm2m::encodeProvisioning(original, {output.data(), capacity}, written));
        CHECK(written == 0);
        CHECK(std::all_of(output.begin(), output.end(), [](std::uint8_t c) { return c == 0xa5; }));
    }
    for (std::size_t cut = 0; cut < canonical.size(); ++cut) {
        restored = original;
        CHECK(!lwm2m::decodeProvisioning({canonical.data(), cut}, restored));
        CHECK(cleared(restored));
    }
    for (std::size_t offset = 0; offset < canonical.size(); ++offset) {
        auto corrupt = canonical;
        corrupt[offset] ^= 1;
        restored = original;
        CHECK(!lwm2m::decodeProvisioning(corrupt, restored));
        CHECK(cleared(restored));
    }
    auto trailing = canonical; trailing.push_back(0);
    CHECK(!lwm2m::decodeProvisioning(trailing, restored)); CHECK(cleared(restored));
    for (unsigned field : {4u, 6u, 8u, 16u, 17u, 18u, 20u, 22u, 24u, 28u, 30u, 31u}) {
        auto corrupt = canonical;
        if (field == 16) corrupt[field] = 1;
        else if (field == 18 || field == 20) corrupt[field] = corrupt[field + 1] = 255;
        else if (field == 22) corrupt[field] = 0;
        else if (field == 24) { corrupt[field] = 29; corrupt[field + 1] = 0; }
        else if (field == 30) corrupt[field] = 129;
        else if (field == 31) corrupt[field] = 65;
        else corrupt[field] ^= 1;
        repairChecksum(corrupt);
        CHECK(!lwm2m::decodeProvisioning(corrupt, restored)); CHECK(cleared(restored));
    }
    auto maximum = original;
    maximum.serverUri.fill('a'); std::memcpy(maximum.serverUri.data(), "coaps://", 8); maximum.uriSize = 255;
    maximum.identitySize = 128; maximum.identity.fill(0xff); maximum.keySize = 64; maximum.key.fill(0);
    maximum.securityInstanceId = maximum.serverInstanceId = 65534; maximum.shortServerId = 65534;
    maximum.lifetimeSeconds = 2147483647;
    CHECK(lwm2m::encodeProvisioning(maximum, bytes, size)); CHECK(size == 479);
    CHECK(lwm2m::decodeProvisioning({bytes.data(), size}, restored)); CHECK(equal(maximum, restored));
    auto nosec = original;
    nosec.clear(); nosec.mode = lwm2m::SecurityMode::NoSec; uri(nosec, "coap://localhost:5683");
    CHECK(lwm2m::encodeProvisioning(nosec, bytes, size));
    CHECK(lwm2m::decodeProvisioning({bytes.data(), size}, restored)); CHECK(equal(nosec, restored));
    restored = original; restored.clear(); CHECK(cleared(restored));
    restored.uriSize = 65535; restored.identitySize = restored.keySize = 65535;
    CHECK(restored.uri().empty() && restored.identityBytes().empty() && restored.keyBytes().empty());
}
void invalidInputs() {
    auto value = sample();
    for (auto text : {"", "coap://localhost", "coaps://", "coaps://user@host", "coaps://host/path", "coaps://host?x=1", "coaps://host#x",
        "coaps://host:", "coaps://host:0", "coaps://host:65536", "coaps://host:999999", "coaps://bad host", "coaps://::1", "coaps://[::1",
        "coaps://[]", "coaps://[bad:host]", "coaps://[::1]:", "coaps://[::1]:abc", "coaps://[fe80::1%2]"}) {
        uri(value, text); CHECK(!lwm2m::validateProvisionedServer(value));
    }
    for (auto text : {"coaps://host", "coaps://host:1", "coaps://host:65535", "coaps://[::1]:5684", "coaps://[::ffff:127.0.0.1]"}) {
        uri(value, text); CHECK(lwm2m::validateProvisionedServer(value));
    }
    value = sample(); value.uriSize = 256; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.identitySize = 129; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.identitySize = 0; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.keySize = 15; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.keySize = 65; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.securityInstanceId = 65535; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.serverInstanceId = 65535; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.shortServerId = 0; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.shortServerId = 65535; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.lifetimeSeconds = 29; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.lifetimeSeconds = 2147483648u; CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.mode = lwm2m::SecurityMode::NoSec; uri(value, "coap://host"); CHECK(!lwm2m::validateProvisionedServer(value));
    value = sample(); value.mode = static_cast<lwm2m::SecurityMode>(1); CHECK(!lwm2m::validateProvisionedServer(value));
}
void fileStore() {
    const auto directory = std::filesystem::current_path() / ("lwm2m-store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(std::filesystem::create_directory(directory));
    CHECK(directory.parent_path() == std::filesystem::current_path());
    const auto file = directory / "provision.bin";
    const auto pending = directory / "provision.bin.pending-interrupted";
    lwm2m::FileProvisioningStore store;
    auto original = sample();
    lwm2m::ProvisionedServer loaded = original;
    CHECK(store.load(loaded).status == lwm2m::Status::InvalidArgument); CHECK(cleared(loaded));
    CHECK(store.commit(original).status == lwm2m::Status::InvalidArgument);
    CHECK(!store.open("")); CHECK(!store.open("folder/"));
    CHECK(store.open(file.string())); CHECK(!store.open(file.string()));
    CHECK(store.load(loaded).status == lwm2m::Status::NotReady); CHECK(cleared(loaded));
    {
        lwm2m::FileProvisioningStore unreachable;
        CHECK(unreachable.open((directory / "missing-parent" / "profile.bin").string()));
        CHECK(unreachable.load(loaded).status != lwm2m::Status::NotReady);
        CHECK(cleared(loaded));
        CHECK(!unreachable.commit(original));
    }
    CHECK(store.commit(original)); CHECK(store.load(loaded)); CHECK(equal(original, loaded));
    store.close(); CHECK(!store.isOpen()); CHECK(store.open(file.string()));
    CHECK(store.load(loaded)); CHECK(equal(original, loaded));
    auto changed = original; changed.lifetimeSeconds = 600;
    { std::ofstream interrupted(pending, std::ios::binary); interrupted << "incomplete"; }
    CHECK(store.load(loaded)); CHECK(equal(original, loaded));
    CHECK(store.commit(changed)); CHECK(store.load(loaded)); CHECK(equal(changed, loaded));
    CHECK(std::filesystem::file_size(pending) == 10);
    auto invalid = original; invalid.keySize = 0;
    CHECK(!store.commit(invalid)); CHECK(store.load(loaded)); CHECK(equal(changed, loaded));
    std::size_t files = 0;
    for (const auto& ignored : std::filesystem::directory_iterator(directory)) { (void)ignored; ++files; }
    CHECK(files == 2);
    { std::fstream corrupt(file, std::ios::binary | std::ios::in | std::ios::out); corrupt.put('X'); }
    loaded = original; CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    CHECK(std::filesystem::is_regular_file(file));
    CHECK(store.commit(original)); CHECK(store.load(loaded)); CHECK(equal(original, loaded));
    { std::ofstream oversized(file, std::ios::binary | std::ios::trunc); for (unsigned i = 0; i <= 512; ++i) oversized.put('x'); }
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    store.close();
    CHECK(std::filesystem::remove(file)); CHECK(std::filesystem::remove(pending)); CHECK(std::filesystem::remove(directory));
}
}
int main() {
    codec(); invalidInputs(); fileStore();
    std::printf("LWM2M_PROVISIONING_OK checks=%u\n", checks);
}

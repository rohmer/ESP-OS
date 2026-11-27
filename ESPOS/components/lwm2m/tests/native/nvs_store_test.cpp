#include <lwm2m/NvsProvisioningStore.h>
#include <nvs.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) { std::fprintf(stderr, "LWM2M_NVS_STORE_FAILED line=%u checks=%u\n", line, checks); std::abort(); }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
std::map<std::string, std::vector<std::uint8_t>> stored;
std::set<unsigned> failAt;
unsigned operations = 0, closes = 0;
bool failAfter = false;
template<class Function> int operation(Function action) {
    const bool fail = failAt.contains(++operations);
    if (fail && !failAfter) return ESP_FAIL;
    const int result = action();
    return fail ? ESP_FAIL : result;
}
void clearFaults() { operations = 0; failAt.clear(); failAfter = false; }
lwm2m::ProvisionedServer sample(unsigned revision = 0) {
    lwm2m::ProvisionedServer server;
    constexpr std::string_view uri = "coaps://127.0.0.1:5684";
    std::memcpy(server.serverUri.data(), uri.data(), uri.size()); server.uriSize = static_cast<std::uint16_t>(uri.size());
    server.identitySize = 4; server.identity[0] = 'e'; server.identity[1] = 0; server.identity[2] = 255; server.identity[3] = 's';
    server.keySize = 16; server.key.fill(static_cast<std::uint8_t>(revision + 1));
    server.lifetimeSeconds = 300 + revision;
    return server;
}
bool equal(const lwm2m::ProvisionedServer& a, const lwm2m::ProvisionedServer& b) {
    std::array<std::uint8_t, lwm2m::ProvisioningMaxBytes> x{}, y{};
    std::size_t sx = 0, sy = 0;
    return lwm2m::encodeProvisioning(a, x, sx) && lwm2m::encodeProvisioning(b, y, sy) && sx == sy &&
        std::equal(x.begin(), x.begin() + sx, y.begin(), y.begin() + sy);
}
bool cleared(const lwm2m::ProvisionedServer& server) {
    return !server.uriSize && !server.identitySize && !server.keySize &&
        std::all_of(server.key.begin(), server.key.end(), [](auto value) { return value == 0; });
}
void basic() {
    stored.clear(); clearFaults();
    lwm2m::NvsProvisioningStore store;
    auto old = sample(), next = sample(1);
    auto loaded = old;
    CHECK(store.load(loaded).status == lwm2m::Status::InvalidArgument); CHECK(cleared(loaded));
    CHECK(store.commit(old).status == lwm2m::Status::InvalidArgument);
    CHECK(!store.open("")); CHECK(!store.open("1234567890123456")); CHECK(!store.open("lwm2m", "12345678901234567"));
    CHECK(store.open()); CHECK(!store.open());
    CHECK(store.load(loaded).status == lwm2m::Status::NotReady); CHECK(cleared(loaded));
    CHECK(store.commit(old)); CHECK(stored["active"] == std::vector<std::uint8_t>{0});
    CHECK(store.load(loaded)); CHECK(equal(loaded, old));
    CHECK(store.commit(next)); CHECK(stored["active"] == std::vector<std::uint8_t>{1});
    CHECK(stored.contains("slot0") && stored.contains("slot1")); CHECK(store.load(loaded)); CHECK(equal(loaded, next));
    store.close(); CHECK(!store.isOpen()); CHECK(store.open());
    CHECK(store.load(loaded)); CHECK(equal(loaded, next));
    auto invalid = old; invalid.keySize = 0;
    clearFaults(); CHECK(!store.commit(invalid)); CHECK(operations == 0);
    CHECK(store.load(loaded)); CHECK(equal(loaded, next));
    const auto saved = stored;
    stored["active"] = {2}; loaded = old;
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    stored = saved; stored.erase("slot1");
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    stored = saved; stored["slot1"][0] ^= 1;
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    CHECK(stored.contains("slot0")); // A corrupt active slot never silently rolls back.
    stored = saved; stored["slot1"].resize(513);
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
    stored = saved; stored["slot1"].clear();
    CHECK(store.load(loaded).status == lwm2m::Status::Malformed); CHECK(cleared(loaded));
}
void failures() {
    const auto old = sample(), next = sample(7);
    unsigned scenarios = 0;
    for (bool after : {false, true}) for (unsigned point = 1; point <= 5; ++point) {
        stored.clear(); clearFaults();
        lwm2m::NvsProvisioningStore store; CHECK(store.open()); CHECK(store.commit(old));
        const auto oldBlob = stored["slot0"];
        clearFaults(); failAt = {point}; failAfter = after;
        CHECK(!store.commit(next));
        clearFaults(); lwm2m::ProvisionedServer loaded;
        CHECK(store.load(loaded)); CHECK(equal(loaded, old)); CHECK(stored["slot0"] == oldBlob);
        ++scenarios;
    }
    for (bool after : {false, true}) for (unsigned point = 1; point <= 5; ++point) {
        stored.clear(); clearFaults();
        lwm2m::NvsProvisioningStore store; CHECK(store.open());
        clearFaults(); failAt = {point}; failAfter = after;
        CHECK(!store.commit(next)); clearFaults(); lwm2m::ProvisionedServer loaded;
        CHECK(store.load(loaded).status == lwm2m::Status::NotReady); CHECK(cleared(loaded));
        ++scenarios;
    }
    for (bool after : {false, true}) {
        stored.clear(); clearFaults();
        lwm2m::NvsProvisioningStore store; CHECK(store.open()); CHECK(store.commit(old));
        clearFaults(); failAt = {5, 6}; failAfter = after;
        CHECK(store.commit(next).status == lwm2m::Status::SessionLost);
        clearFaults(); lwm2m::ProvisionedServer loaded;
        CHECK(store.load(loaded)); CHECK(equal(loaded, old) || equal(loaded, next));
        CHECK(stored.contains("slot0") && stored.contains("slot1"));
        ++scenarios;
    }
    CHECK(scenarios == 22);
    // Simulate interruption while preparing an unpublished replacement.
    stored.clear(); clearFaults();
    lwm2m::NvsProvisioningStore store; CHECK(store.open()); CHECK(store.commit(old));
    stored["slot1"] = {1, 2, 3};
    lwm2m::ProvisionedServer loaded;
    CHECK(store.load(loaded)); CHECK(equal(loaded, old));
    std::array<std::uint8_t, lwm2m::ProvisioningMaxBytes> blob{}; std::size_t size = 0;
    CHECK(lwm2m::encodeProvisioning(next, blob, size)); stored["slot1"] = {blob.begin(), blob.begin() + size};
    CHECK(store.load(loaded)); CHECK(equal(loaded, old));
    stored["active"] = {1}; CHECK(store.load(loaded)); CHECK(equal(loaded, next));
}
}

extern "C" int nvs_open_from_partition(const char*, const char*, int, nvs_handle_t* output) {
    return operation([&] { *output = 7; return ESP_OK; });
}
extern "C" void nvs_close(nvs_handle_t) { ++closes; }
extern "C" int nvs_get_u8(nvs_handle_t, const char* name, std::uint8_t* value) {
    return operation([&] {
        auto found = stored.find(name);
        if (found == stored.end()) return ESP_ERR_NVS_NOT_FOUND;
        if (found->second.size() != 1) return ESP_FAIL;
        *value = found->second[0]; return ESP_OK;
    });
}
extern "C" int nvs_set_u8(nvs_handle_t, const char* name, std::uint8_t value) {
    return operation([&] { stored[name] = {value}; return ESP_OK; });
}
extern "C" int nvs_get_blob(nvs_handle_t, const char* name, void* output, std::size_t* size) {
    return operation([&] {
        auto found = stored.find(name);
        if (found == stored.end()) return ESP_ERR_NVS_NOT_FOUND;
        if (output && *size < found->second.size()) { *size = found->second.size(); return ESP_ERR_NVS_INVALID_LENGTH; }
        *size = found->second.size();
        if (output && *size) std::memcpy(output, found->second.data(), *size);
        return ESP_OK;
    });
}
extern "C" int nvs_set_blob(nvs_handle_t, const char* name, const void* value, std::size_t size) {
    return operation([&] {
        const auto* bytes = static_cast<const std::uint8_t*>(value);
        stored[name] = {bytes, bytes + size}; return ESP_OK;
    });
}
extern "C" int nvs_erase_key(nvs_handle_t, const char* name) {
    return operation([&] { return stored.erase(name) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND; });
}
extern "C" int nvs_commit(nvs_handle_t) { return operation([] { return ESP_OK; }); }

int main() {
    basic(); failures();
    CHECK(closes >= 24);
    std::printf("LWM2M_NVS_STORE_OK checks=%u failure_scenarios=22\n", checks);
}

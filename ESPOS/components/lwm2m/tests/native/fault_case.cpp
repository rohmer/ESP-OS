#include <Lwm2m.h>
#include <esp_heap_caps.h>
#include <array>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) {
        std::fprintf(stderr, "LWM2M_FAULT_FAILED line=%u checks=%u\n", line, checks);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
void emptyHeap() {
    CHECK(fake_heap_caps_allocations.empty());
    CHECK(fake_heap_caps_sizes.empty());
}
lwm2m::Endpoint endpoint() {
    lwm2m::Endpoint peer;
    peer.address[0] = 127; peer.address[3] = 1; peer.port = 5683;
    return peer;
}
struct Peer final : lwm2m::DatagramTransport {
    unsigned sends{0}, receives{0};
    bool autoRegister{false}, registrationReplied{false};
    std::array<std::uint8_t, 128> incoming{};
    std::size_t queued{0};
    lwm2m::IoResult sendTo(lwm2m::Bytes input, const lwm2m::Endpoint&, std::uint32_t) noexcept override {
        ++sends;
        if (autoRegister && !registrationReplied && input.size() >= 4 && input[1] == 2) {
            const auto token = input[0] & 15;
            incoming[0] = static_cast<std::uint8_t>(0x60 | token);
            incoming[1] = 65; incoming[2] = input[2]; incoming[3] = input[3];
            std::memcpy(incoming.data() + 4, input.data() + 4, token);
            queued = 4 + token;
            incoming[queued++] = 0x82; incoming[queued++] = 'r'; incoming[queued++] = 'd';
            incoming[queued++] = 0x01; incoming[queued++] = 'f';
            registrationReplied = true;
        }
        return {lwm2m::Status::Ok, input.size()};
    }
    lwm2m::IoResult receive(lwm2m::MutableBytes output, lwm2m::Endpoint& sender, std::uint32_t) noexcept override {
        ++receives;
        if (queued) {
            CHECK(output.size() >= queued);
            std::memcpy(output.data(), incoming.data(), queued);
            const auto size = queued;
            queued = 0;
            sender = endpoint();
            return {lwm2m::Status::Ok, size};
        }
        return {lwm2m::Status::Timeout, 0};
    }
};
lwm2m::Config configuration() {
    lwm2m::Config config;
    config.endpointName = "espos-fault";
    config.serverUri = "coap://127.0.0.1:5683";
    config.allowInsecure = true;
    config.placement = grasp::Placement::Internal;
    return config;
}
lwm2m::Result read(lwm2m::Path, lwm2m::Value& value, void*) noexcept {
    value = lwm2m::Value::integer(42);
    return lwm2m::Result::success();
}
std::array<lwm2m::Resource, 2> resources() {
    return {{{{3300, 0, 5700}, lwm2m::ValueType::Integer, read},
             {{3300, 1, 5700}, lwm2m::ValueType::Integer, read}}};
}
std::size_t allocationStages() {
    emptyHeap(); fake_heap_caps_reset();
    std::size_t stages = 0;
    {
        Peer peer; lwm2m::Client client;
        const auto objects = resources();
        CHECK(client.configure(peer, endpoint(), configuration(), objects));
        CHECK(client.configured() && !client.registered());
        CHECK(peer.sends == 0 && peer.receives == 0);
        stages = fake_heap_caps_attempts;
        CHECK(stages >= 8);
        CHECK(client.memoryUsage().usedBlocks > 0);
    }
    emptyHeap();
    return stages;
}
void failures(std::size_t stages) {
    for (std::size_t stage = 1; stage <= stages; ++stage) {
        emptyHeap(); fake_heap_caps_reset(); fake_heap_caps_fail_at_attempt = stage;
        {
            Peer peer; lwm2m::Client client;
            const auto objects = resources();
            const auto result = client.configure(peer, endpoint(), configuration(), objects);
            CHECK(result.status == lwm2m::Status::NoMemory);
            CHECK(!client.configured() && !client.registered());
            CHECK(peer.sends == 0 && peer.receives == 0);
            CHECK(client.reset());
        }
        emptyHeap();
    }
    emptyHeap(); fake_heap_caps_reset();
    {
        Peer peer; lwm2m::Client client;
        auto config = configuration();
        config.placement = grasp::Placement::RequireExternal;
        fake_heap_caps_external_total = 0;
        CHECK(client.configure(peer, endpoint(), config).status == lwm2m::Status::NoMemory);
        CHECK(!client.configured() && peer.sends == 0);
    }
    emptyHeap();
}
void invalidArguments() {
    fake_heap_caps_reset();
    {
        Peer peer; lwm2m::Client client;
        const auto before = fake_heap_caps_attempts;
        auto config = configuration(); config.endpointName = {};
        CHECK(client.configure(peer, endpoint(), config).status == lwm2m::Status::InvalidArgument);
        CHECK(fake_heap_caps_attempts == before);
        config = configuration(); config.allowInsecure = false;
        CHECK(!client.configure(peer, endpoint(), config));
        CHECK(fake_heap_caps_attempts == before);
        config = configuration(); config.serverUri = "coaps://127.0.0.1:5684";
        CHECK(!client.configure(peer, endpoint(), config));
        CHECK(fake_heap_caps_attempts == before);
        auto invalid = endpoint(); invalid.port = 0;
        CHECK(!client.configure(peer, invalid, configuration()));
        CHECK(fake_heap_caps_attempts == before && peer.sends == 0 && peer.receives == 0);
    }
    emptyHeap();
}
void ownership() {
    for (unsigned cycle = 0; cycle < 256; ++cycle) {
        fake_heap_caps_reset();
        {
            Peer peer; lwm2m::Client client;
            const auto objects = resources();
            CHECK(client.configure(peer, endpoint(), configuration(), objects));
            CHECK(client.configured() && !client.registered());
            CHECK(client.poll(0));
            CHECK(peer.sends > 0);
            CHECK(client.state() == lwm2m::State::Registering);
            CHECK(client.reset());
            CHECK(!client.configured() && client.memoryUsage().usedBytes == 0);
            const auto sends = peer.sends;
            CHECK(client.configure(peer, endpoint(), configuration(), objects));
            CHECK(client.configured() && !client.registered() && peer.sends == sends);
        }
        emptyHeap();
    }
}
void operationFailures() {
    // Each resource URI has three separately allocated CoAP path options.
    // Fail each parse stage for GET, PUT and POST and ensure incomplete parsing
    // never reaches an application callback, even if the provider keeps going.
    for (unsigned method : {1u, 3u, 2u}) {
        for (std::size_t stage = 1; stage <= 3; ++stage) {
            emptyHeap(); fake_heap_caps_reset();
            {
                unsigned callbacks = 0;
                const auto get = [](lwm2m::Path, lwm2m::Value& value, void* context) noexcept {
                    ++*static_cast<unsigned*>(context);
                    value = lwm2m::Value::integer(42);
                    return lwm2m::Result::success();
                };
                const auto put = [](lwm2m::Path, const lwm2m::Value&, void* context) noexcept {
                    ++*static_cast<unsigned*>(context);
                    return lwm2m::Result::success();
                };
                const auto execute = [](lwm2m::Path, lwm2m::Bytes, void* context) noexcept {
                    ++*static_cast<unsigned*>(context);
                    return lwm2m::Result::success();
                };
                const std::array<lwm2m::Resource, 2> objects{{
                    {{3300, 0, 5700}, lwm2m::ValueType::Integer, get, put, nullptr, &callbacks},
                    {{3300, 0, 5701}, lwm2m::ValueType::Integer, nullptr, nullptr, execute, &callbacks}}};
                Peer peer; peer.autoRegister = true;
                lwm2m::Client client;
                CHECK(client.configure(peer, endpoint(), configuration(), objects));
                for (unsigned attempt = 0; !client.registered() && attempt < 4; ++attempt) CHECK(client.poll(0));
                CHECK(client.registered());
                const std::array<std::uint8_t, 19> request{0x41, static_cast<std::uint8_t>(method), 0x32, 0x10, 0x55,
                    0xb4, '3', '3', '0', '0', 0x01, '0', 0x04, '5', '7', '0',
                    static_cast<std::uint8_t>(method == 2 ? '1' : '0'), 0x10, 0xff};
                std::memcpy(peer.incoming.data(), request.data(), 17);
                peer.queued = 17;
                if (method == 1) {
                    peer.incoming[peer.queued++] = 0x60; // Accept: text/plain
                } else {
                    peer.incoming[peer.queued++] = 0x10; // Content-Format: text/plain
                    peer.incoming[peer.queued++] = 0xff;
                    peer.incoming[peer.queued++] = '4';
                    peer.incoming[peer.queued++] = '4';
                }
                fake_heap_caps_fail_at_attempt = fake_heap_caps_attempts + stage;
                const auto result = client.poll(0);
                CHECK(result.status == lwm2m::Status::NoMemory);
                CHECK(callbacks == 0);
                CHECK(client.reset());
            }
            emptyHeap();
        }
    }
}
} // namespace
int main() {
    const auto stages = allocationStages();
    failures(stages); invalidArguments(); ownership(); operationFailures();
    std::printf("LWM2M_FAULT_OK checks=%u allocation_stages=%zu ownership_cycles=256\n", checks, stages);
}

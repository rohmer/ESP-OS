#include <ESPHomeAPI.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

using namespace espos::esphome_api;
namespace {
volatile std::sig_atomic_t stopped = 0;
void signalStop(int) { stopped = 1; }
bool relay = false;
bool setRelay(void*, bool value) noexcept { relay = value; return true; }
bool check(Result result) { if (result) return true; std::fprintf(stderr, "%s\n", errorName(result.error)); return false; }
}
int main(int argc, char** argv) {
    Config config;
    config.name = "esp-os-native";
    config.friendlyName = "ESP-OS native example";
    config.macAddress = "02:00:00:00:00:01"; // Local example identity; use a unique real device MAC on hardware.
    config.bindAddress = "127.0.0.1";
    if (argc == 2 && std::string_view(argv[1]) == "--plaintext") config.transport = Transport::Plaintext;
    else if (argc != 1) { std::fprintf(stderr, "Usage: esphome_api_example [--plaintext]\n"); return 2; }
    else {
        const auto* key = std::getenv("ESPOS_ESPHOME_PSK");
        if (!key || !parseEncryptionKey(key, config.noisePsk)) {
            std::fprintf(stderr, "Set ESPOS_ESPHOME_PSK to a nonzero 32-byte base64 key.\n"); return 2;
        }
    }
    Server server;
    Entity uptime;
    uptime.type = EntityType::Sensor; uptime.key = entityKey("uptime"); uptime.objectId = "uptime";
    uptime.name = "Uptime"; uptime.unit = "s"; uptime.accuracyDecimals = 0; uptime.deviceClass = "duration";
    Entity output;
    output.type = EntityType::Switch; output.key = entityKey("relay"); output.objectId = "relay";
    output.name = "Demo relay"; output.write = setRelay;
    if (!check(server.addEntity(uptime)) || !check(server.addEntity(output)) ||
        !check(server.publishSensor(uptime.key, 0)) || !check(server.publishSwitch(output.key, relay)) ||
        !check(server.begin(config))) return 1;
    std::printf("ESP-OS native API on 127.0.0.1:%u (%s). Ctrl+C stops.\n", server.port(),
        config.transport == Transport::NoisePsk ? "Noise" : "plaintext");
    std::signal(SIGINT, signalStop); std::signal(SIGTERM, signalStop);
    const auto start = std::chrono::steady_clock::now();
    while (!stopped) {
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count();
        if (!check(server.publishSensor(uptime.key, static_cast<float>(seconds))) || !check(server.poll())) return 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    server.stop();
}

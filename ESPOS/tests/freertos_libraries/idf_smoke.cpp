// Isolated firmware verification only. Copy into a freshly generated project's
// main/minimal.cpp; do not add this to an application's normal startup.
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "core_mqtt.h"
#include "core_mqtt_serializer.h"
#include "core_mqtt_agent.h"
#include "espos_mqtt_agent.h"
#include "core_sntp_client.h"
#include "core_sntp_serializer.h"
#include "core_json.h"
#include "core_pkcs11.h"
#include "pkcs11_smoke.h"
#include "mbedtls/build_info.h"
#include "psa/crypto.h"

static_assert(MBEDTLS_VERSION_MAJOR == 4, "Application must retain ESP-IDF's Mbed TLS 4 headers");

static void check(bool condition, const char *message)
{
    if (!condition) { ESP_LOGE("core_smoke", "%s", message); abort(); }
}

static void smoke(void *)
{
    const char json[] = "{\"sensor\":{\"value\":42}}";
    check(JSON_Validate(json, sizeof(json)-1) == JSONSuccess, "JSON validation");
    const char *found = nullptr; size_t length = 0;
    check(JSON_SearchConst(json, sizeof(json)-1, "sensor.value", 12, &found, &length, nullptr) == JSONSuccess &&
          length == 2 && !memcmp(found, "42", 2), "JSON search");
    check(JSON_Validate("{bad}", 5) != JSONSuccess, "JSON invalid input");
    bool match = false;
    check(MQTT_MatchTopic("sensors/room/temp", 17, "sensors/+/temp", 14, &match) == MQTTSuccess && match,
          "MQTT topic matching");
    uint8_t packet[48]{};
    MQTTFixedBuffer_t buffer{packet, sizeof(packet)};
    check(MQTT_SerializePingreq(&buffer) == MQTTSuccess && packet[0] == 0xc0 && packet[1] == 0,
          "MQTT serializer");
    SntpTimestamp_t time{3900000000U, 0};
    check(Sntp_SerializeRequest(&time, 0x12345678, packet, sizeof(packet)) == SntpSuccess &&
          (packet[0] & 7) == 3 && ((packet[0] >> 3) & 7) == 4, "SNTP serializer");

    MQTTAgentMessageContext_t queue{};
    MQTTAgentMessageInterface_t interface{};
    check(ESPOS_MQTTAgentMessageInterfaceInit(&queue, &interface), "MQTT Agent port init");
    MQTTAgentCommand_t *commands[ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE]{};
    for (auto &command : commands) {
        command = interface.getCommand(0);
        check(command != nullptr, "Agent command pool acquisition");
    }
    check(interface.getCommand(0) == nullptr, "Agent command pool bound");
    check(interface.send(interface.pMsgCtx, &commands[0], 0), "Agent queue send");
    MQTTAgentCommand_t *received = nullptr;
    check(interface.recv(interface.pMsgCtx, &received, 0) && received == commands[0], "Agent queue receive");
    for (auto *command : commands) check(interface.releaseCommand(command), "Agent command release");
    check(!interface.releaseCommand(commands[0]), "Agent duplicate release");
    ESPOS_MQTTAgentMessageInterfaceDeinit(&queue);

    check(psa_crypto_init() == PSA_SUCCESS, "SDK PSA initialization");
    uint8_t hash[32]{}; size_t hash_size = 0;
    static const uint8_t expected[32] = {
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    check(psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>("abc"), 3,
                           hash, sizeof(hash), &hash_size) == PSA_SUCCESS &&
          hash_size == sizeof(hash) && !memcmp(hash, expected, sizeof(hash)), "SDK SHA256 before PKCS11");
    check(espos_pkcs11_smoke(), "PKCS11 RNG, EC signing and persistent objects");
    check(psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>("abc"), 3,
                           hash, sizeof(hash), &hash_size) == PSA_SUCCESS &&
          hash_size == sizeof(hash) && !memcmp(hash, expected, sizeof(hash)), "SDK SHA256 after PKCS11");
    ESP_LOGI("core_smoke", "ESPOS_CORE_LIBRARIES_READY: protocols, Agent queue, PKCS11 signing/persistence, SDK crypto passed");
    vTaskDelete(nullptr);
}

extern "C" void app_main(void)
{
    check(xTaskCreate(smoke, "core_smoke", 16384, nullptr, 5, nullptr) == pdPASS, "Smoke task creation");
}

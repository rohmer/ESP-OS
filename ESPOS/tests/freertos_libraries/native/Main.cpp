#include "core_mqtt.h"
#include "core_mqtt_agent.h"
#include "core_mqtt_serializer.h"
#include "core_sntp_client.h"
#include "core_sntp_serializer.h"
#include "core_json.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>

static void check(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

int main()
{
    try {
        const char json[] = "{\"network\":{\"enabled\":true},\"values\":[3,7]}";
        check(JSON_Validate(json, sizeof(json)-1) == JSONSuccess, "Valid JSON was rejected");
        const char *value = nullptr; size_t length = 0;
        check(JSON_SearchConst(json, sizeof(json)-1, "values[1]", 9, &value, &length, nullptr) == JSONSuccess &&
              length == 1 && value[0] == '7', "Nested JSON lookup failed");
        check(JSON_Validate("{\"x\":}", 6) != JSONSuccess, "Malformed JSON accepted");

        bool match = false;
        check(MQTT_MatchTopic("sensor/room/temp", 16, "sensor/+/temp", 13, &match) == MQTTSuccess && match,
              "MQTT wildcard topic did not match");
        check(MQTT_MatchTopic("sensor/room/temp", 16, "sensor/+/humidity", 17, &match) == MQTTSuccess && !match,
              "Different MQTT topic unexpectedly matched");
        uint8_t packet[48]{};
        MQTTFixedBuffer_t buffer{packet, sizeof(packet)};
        check(MQTT_SerializePingreq(&buffer) == MQTTSuccess && packet[0] == 0xc0 && packet[1] == 0,
              "MQTT PINGREQ wire format is incorrect");
        check(MQTTAgent_Init(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 0) == MQTTBadParameter,
              "Agent did not validate its arguments");

        SntpTimestamp_t time{3900000000U, 0};
        check(Sntp_SerializeRequest(&time, 0x12345678, packet, sizeof(packet)) == SntpSuccess &&
              (packet[0] & 7) == 3 && ((packet[0] >> 3) & 7) == 4,
              "SNTP client request wire format is incorrect");
        uint32_t seconds = 0, microseconds = 0;
        const SntpTimestamp_t rollover{100U, 0};
        check(Sntp_ConvertToUnixTime(&rollover, &seconds, &microseconds) == SntpSuccess &&
              seconds > 2000000000U && microseconds == 0, "SNTP era rollover conversion failed");
        std::puts("JSON validation/search, MQTT topic/wire format, Agent API and SNTP era/wire tests passed");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what()); return 1;
    }
}

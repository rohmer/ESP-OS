#include <cstring>
#include <espos/RuntimeSettings.h>
// Call from an application's serialized settings controller. No secrets in logs.
bool saveMqttOverride() {
    static constexpr char json[] = "{\"broker_uri\":\"mqtts://broker.example.test:8883\"}";
    return espos::settings::write("mqtt", json, std::strlen(json), 1) ==
           espos::settings::Result::Ok;
}
bool saveMqttCredentials(const char *json, std::size_t length) {
    return espos::settings::write("mqtt_auth", json, length, 1, espos::settings::Format::Json,
                                  true) == espos::settings::Result::Ok;
}

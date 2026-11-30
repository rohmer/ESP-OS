#pragma once
#include <cstdint>
#include <string>
namespace fixture {
inline unsigned restarts{},notifications{},mkdirs{},wifiRequests{},mqttReloads{};
inline std::int64_t clockUs=1000000;
inline int wifiResult{};
inline std::string ssid,password;
}

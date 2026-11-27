#pragma once

#include <string>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

// Keep one JSON specialization across the serializers and the runtime. On the
// native ESP-IDF device, nested values, keys, text, binary data and dump() results all prefer
// PSRAM through Grasp, with internal RAM fallback when PSRAM is unavailable.
// The desktop editor and Arduino toolkit retain their allocator contracts.
// Arduino-ESP32 also defines ESP_PLATFORM, but its standalone toolkit does not
// supply Grasp or require C++20.
#if defined(ESP_PLATFORM) && !defined(ARDUINO)
#include <grasp/json/Json.h>
namespace lvjson {
using Json = grasp::json::Document<grasp::Placement::PreferExternal>;
using String = Json::string_t;
template<class T> using Allocator = grasp::json::Allocator<T, grasp::Placement::PreferExternal>;
}
#else
#include "../../3rdParty/JSON/json.hpp"
namespace lvjson {
using Json = nlohmann::json;
using String = Json::string_t;
template<class T> using Allocator = std::allocator<T>;
}
#endif

namespace lvjson {
using Bytes = Json::binary_t::container_type;
template<class T> using Vector = std::vector<T, Allocator<T>>;
template<class K, class V, class Compare = std::less<K>>
using Map = std::map<K, V, Compare, Allocator<std::pair<const K, V>>>;
template<class T, class Compare = std::less<T>> using Set = std::set<T, Compare, Allocator<T>>;
struct StringLess {
    using is_transparent = void;
    bool operator()(std::string_view left, std::string_view right) const noexcept { return left < right; }
};
template<class V> using StringMap = Map<String, V, StringLess>;
using StringSet = Set<String, StringLess>;

// Construct the binary tag before assigning its container so allocation failure
// while creating the tag leaves a valid, destructible JSON value.
inline Json MakeBinary(Bytes bytes)
{
    Json value(Json::value_t::binary);
    value.get_binary() = Json::binary_t(std::move(bytes));
    return value;
}
}

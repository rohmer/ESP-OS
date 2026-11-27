#include <grasp/json/Json.h>
#include <cassert>
#include <cstdint>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

using grasp::Placement;
using grasp::json::Document;
using grasp::json::Json;

int main() {
    using Allocator = grasp::json::Allocator<int, Placement::Internal>;
    static_assert(std::allocator_traits<Allocator>::is_always_equal::value);
    static_assert(Allocator{}.placement() == Placement::Internal);
    static_assert(std::is_same_v<Json::string_t, grasp::json::String<>>);
    static_assert(std::is_same_v<typename Document<Placement::Internal>::string_t::allocator_type,
                                 grasp::json::Allocator<char, Placement::Internal>>);
    Allocator integerAllocator;
    grasp::json::Allocator<char, Placement::Internal> charAllocator{integerAllocator};
    assert(integerAllocator == charAllocator);
    assert(!(integerAllocator == grasp::json::Allocator<int, Placement::RequireExternal>{}));

    auto document = Json::parse(R"({"name":"caf\u00e9 \u03c2 \ud83d\ude00","items":[1,true,null,{"nested":"a deliberately long string that exceeds any small string optimization buffer"}],"value":1.25,"max":18446744073709551615})");
    assert(document["name"].get_ref<const Json::string_t&>() == "caf\xc3\xa9 \xcf\x82 \xf0\x9f\x98\x80");
    assert(document["items"][1].get<bool>());
    assert(document["items"][2].is_null());
    assert(document["value"].get<double>() == 1.25);
    assert(document["max"].get<std::uint64_t>() == UINT64_MAX);
    const std::string key = "a std string key which must interoperate with the custom string allocator";
    document[key] = 17;
    assert(document.at(key).get<int>() == 17);
    assert(document.contains(key) && document.find(key) != document.end());
    auto serialized = document.dump();
    static_assert(std::is_same_v<decltype(serialized), grasp::json::String<>>);
    assert(Json::parse(serialized) == document);
    auto ascii = document.dump(-1, ' ', true);
    assert(ascii.find("\\u03c2") != Json::string_t::npos);
    assert(Json::parse(ascii) == document);

    auto copy = document;
    copy["items"][0] = 99;
    assert(document["items"][0].get<int>() == 1);
    auto moved = std::move(copy);
    assert(copy.is_null() && moved["items"][0].get<int>() == 99);
    auto invalid = Json::parse("{invalid", nullptr, false);
    assert(invalid.is_discarded());
    assert(!Json::accept("[1,]"));

    grasp::json::Binary<> bytes(512, std::uint8_t{0xa5});
    auto binary = Json::binary(std::move(bytes));
    assert(binary.is_binary() && binary.get_binary().size() == 512);
    assert(binary.get_binary()[400] == 0xa5);
    assert(binary.dump().find("165") != Json::string_t::npos);

    using Internal = Document<Placement::Internal>;
    auto internal = Internal::parse(serialized);
    assert(std::string_view(internal["name"].get_ref<const Internal::string_t&>()) == std::string_view(document["name"].get_ref<const Json::string_t&>()));
    assert(Internal::parse(internal.dump()) == internal);
    bool failed = false;
    try { auto unavailable = Document<Placement::RequireExternal>::parse("{\"requires\":[1,2,3]}"); (void)unavailable; }
    catch (const std::bad_alloc&) { failed = true; }
    assert(failed); // Generic hosts cannot supply strict external RAM.
}

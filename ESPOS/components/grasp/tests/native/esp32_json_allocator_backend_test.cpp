#include <grasp/json/Json.h>
#include <grasp/Diagnostics.h>
#include <esp_heap_caps.h>
#include <cassert>
#include <cstdint>
#include <new>
#include <string>
#include <utility>

using grasp::Placement;
using grasp::Region;
template<Placement P> using Document = grasp::json::Document<P>;

constexpr char source[] = R"({"a long object key which allocates a character buffer":{"message":"A long nested string with UTF-8 escapes caf\u00e9 \u03c2 \ud83d\ude00 and more text to force allocation.","items":[1,2,3,{"another long object key that is not stored inline":"A different long string value that requires its own allocated character buffer."}]}})";

void empty() {
    assert(fake_heap_caps_allocations.empty());
    assert(fake_heap_caps_sizes.empty());
}

template<class Json> void placement(const Json& value, Region expected) {
    if (value.is_object()) {
        const auto& object = value.template get_ref<const typename Json::object_t&>();
        assert(grasp::regionOf(&object) == expected);
        for (const auto& item : object) {
            if (item.first.size() > 64) assert(grasp::regionOf(item.first.data()) == expected);
            placement(item.second, expected);
        }
    } else if (value.is_array()) {
        const auto& array = value.template get_ref<const typename Json::array_t&>();
        assert(grasp::regionOf(&array) == expected);
        if (!array.empty()) assert(grasp::regionOf(array.data()) == expected);
        for (const auto& item : array) placement(item, expected);
    } else if (value.is_string()) {
        const auto& text = value.template get_ref<const typename Json::string_t&>();
        assert(grasp::regionOf(&text) == expected);
        if (text.size() > 64) assert(grasp::regionOf(text.data()) == expected);
    } else if (value.is_binary()) {
        const auto& binary = value.get_binary();
        assert(grasp::regionOf(&binary) == expected);
        if (!binary.empty()) assert(grasp::regionOf(binary.data()) == expected);
    }
}

template<Placement P> void workload(Region expected) {
    using Json = Document<P>;
    {
        auto document = Json::parse(source);
        const std::string key(96, 'k');
        document[key] = grasp::json::String<P>(512, 'v');
        assert(document.at(key).template get_ref<const typename Json::string_t&>().size() == 512);
        assert(document.contains(key) && document.find(key) != document.end());
        document["binary"] = Json::binary(grasp::json::Binary<P>(1024, std::uint8_t{0xb4}));
        placement(document, expected);
        auto serialized = document.dump();
        assert(serialized.size() > 1024 && grasp::regionOf(serialized.data()) == expected);
        auto parsed = Json::parse(serialized);
        placement(parsed, expected);
        auto copy = document;
        placement(copy, expected);
        auto moved = std::move(copy);
        assert(copy.is_null());
        placement(moved, expected);
        assert(!fake_heap_caps_allocations.empty());
        for (const auto& allocation : fake_heap_caps_allocations) {
            const auto caps = allocation.second;
            assert(expected == Region::External ? (caps & MALLOC_CAP_SPIRAM) != 0 :
                   (caps & MALLOC_CAP_SPIRAM) == 0);
        }
    }
    empty();
}

int main() {
    empty(); fake_heap_caps_reset();
    workload<Placement::RequireExternal>(Region::External);
    fake_heap_caps_reset();
    workload<Placement::PreferExternal>(Region::External);
    fake_heap_caps_reset(); fake_heap_caps_fail_external = true;
    workload<Placement::PreferExternal>(Region::Internal);
    assert(fake_heap_caps_external_attempts > 0 && fake_heap_caps_internal_attempts > 0);
    fake_heap_caps_reset();
    workload<Placement::Internal>(Region::Internal);
    assert(fake_heap_caps_external_attempts == 0);
    fake_heap_caps_reset(); fake_heap_caps_external_total = 0;
    bool failed = false;
    try { auto document = Document<Placement::RequireExternal>::parse(source); (void)document; }
    catch (const std::bad_alloc&) { failed = true; }
    assert(failed); empty();

    // Every Grasp-backed parser allocation is failed in turn, not just the
    // first allocation. Partial trees and parser-owned DOM values must clean up.
    using Strict = Document<Placement::RequireExternal>;
    fake_heap_caps_reset();
    { auto document = Strict::parse(source); placement(document, Region::External); }
    const auto attempts = fake_heap_caps_attempts;
    assert(attempts > 10); empty();
    for (std::size_t index = 1; index <= attempts; ++index) {
        fake_heap_caps_reset(); fake_heap_caps_fail_at_attempt = index;
        bool allocationFailed = false;
        try { auto document = Strict::parse(source); (void)document; }
        catch (const std::bad_alloc&) { allocationFailed = true; }
        assert(allocationFailed);
        empty();
    }
    fake_heap_caps_reset();
    { auto discarded = Strict::parse("{\"allocated\":[{\"long key before invalid syntax\":\"long allocated value before error\"},]}", nullptr, false);
      assert(discarded.is_discarded()); }
    empty();
}

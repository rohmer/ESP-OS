#include <grasp/json/Json.h>
#include <grasp/Diagnostics.h>
#include <esp_heap_caps.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

using grasp::Placement;
using grasp::Region;
using Native = nlohmann::json;

template<class Json> Json payload() {
    auto value = Json::parse(R"({"a long object key whose character buffer is allocated separately":{"items":[7,true,null],"text":"a long string value that exceeds inline string capacity and must be copied into the destination allocator"}})");
    using Bytes = typename Json::binary_t::container_type;
    value["binary"] = Json::binary(Bytes(512, std::uint8_t{0xbc}), 42);
    value["binary_no_subtype"] = Json::binary(Bytes{1,2,3});
    value["empty_binary"] = Json::binary(Bytes{}, std::numeric_limits<std::uint64_t>::max());
    return value;
}

template<class Json> void check_values(const Json& value) {
    assert(value.is_object());
    assert(value.at("a long object key whose character buffer is allocated separately").at("items")[0].template get<int>() == 7);
    const auto& binary = value.at("binary");
    assert(binary.is_binary() && binary.get_binary().size() == 512);
    assert(binary.get_binary()[400] == 0xbc && binary.get_binary().has_subtype());
    assert(binary.get_binary().subtype() == 42);
    assert(value.at("binary_no_subtype").is_binary());
    assert(!value.at("binary_no_subtype").get_binary().has_subtype());
    assert(value.at("binary_no_subtype").get_binary()[2] == 3);
    assert(value.at("empty_binary").is_binary() && value.at("empty_binary").get_binary().empty());
    assert(value.at("empty_binary").get_binary().has_subtype());
    assert(value.at("empty_binary").get_binary().subtype() == std::numeric_limits<std::uint64_t>::max());
}

template<class Json> void check_placement(const Json& value, Region region) {
    if (value.is_object()) {
        const auto& object = value.template get_ref<const typename Json::object_t&>();
        assert(grasp::regionOf(&object) == region);
        for (const auto& entry : object) {
            if (entry.first.size() > 64) assert(grasp::regionOf(entry.first.data()) == region);
            check_placement(entry.second, region);
        }
    } else if (value.is_array()) {
        const auto& array = value.template get_ref<const typename Json::array_t&>();
        assert(grasp::regionOf(&array) == region);
        if (!array.empty()) assert(grasp::regionOf(array.data()) == region);
        for (const auto& entry : array) check_placement(entry, region);
    } else if (value.is_string()) {
        const auto& text = value.template get_ref<const typename Json::string_t&>();
        assert(grasp::regionOf(&text) == region);
        if (text.size() > 64) assert(grasp::regionOf(text.data()) == region);
    } else if (value.is_binary()) {
        const auto& bytes = value.get_binary();
        assert(grasp::regionOf(&bytes) == region);
        if (!bytes.empty()) assert(grasp::regionOf(bytes.data()) == region);
    }
}

template<class Json> void inspect(const Json& value) {
    check_values(value);
    if constexpr (!std::is_same_v<Json, Native>) {
        constexpr auto policy = typename Json::allocator_type{}.placement();
        constexpr auto region = policy == Placement::PreferExternal || policy == Placement::RequireExternal ? Region::External : Region::Internal;
        check_placement(value, region);
    }
}

template<class Source, class Target> void conversion_pair() {
    assert(fake_heap_caps_allocations.empty()); fake_heap_caps_reset();
    {
        Source source = payload<Source>();
        Target copied(source);
        inspect(copied); inspect(source);
        assert(copied.at("binary").get_binary().data() != source.at("binary").get_binary().data());
        copied["binary"].get_binary()[0] = 99;
        assert(source["binary"].get_binary()[0] == 0xbc);

        Target assigned = Target::array();
        assigned = source;
        inspect(assigned); inspect(source);

        Source move_source = payload<Source>();
        const auto* previous = move_source["binary"].get_binary().data();
        Target moved(std::move(move_source));
        inspect(moved);
        if constexpr (std::is_same_v<Source, Target>) assert(move_source.is_null());
        else { inspect(move_source); assert(moved["binary"].get_binary().data() != previous); }

        Source assignment_source = payload<Source>();
        Target move_assigned = Target::object();
        move_assigned = std::move(assignment_source);
        inspect(move_assigned);
        if constexpr (std::is_same_v<Source, Target>) assert(assignment_source.is_null());
        else inspect(assignment_source);
    }
    assert(fake_heap_caps_allocations.empty() && fake_heap_caps_sizes.empty());
}

template<Placement P> void all_targets() {
    using Source = grasp::json::Document<P>;
    conversion_pair<Source, grasp::json::Document<Placement::Default>>();
    conversion_pair<Source, grasp::json::Document<Placement::Internal>>();
    conversion_pair<Source, grasp::json::Document<Placement::PreferExternal>>();
    conversion_pair<Source, grasp::json::Document<Placement::RequireExternal>>();
    conversion_pair<Source, Native>();
    conversion_pair<Native, Source>();
}

int main() {
    all_targets<Placement::Default>();
    all_targets<Placement::Internal>();
    all_targets<Placement::PreferExternal>();
    all_targets<Placement::RequireExternal>();

    std::puts("JSON_CONVERSION_MATRIX_OK pairs=24"); std::fflush(stdout);

    // A failed conversion must destroy only its partially-created destination.
    // The source remains intact and owns exactly its original allocations.
    using Source = grasp::json::Document<Placement::Internal>;
    using Target = grasp::json::Document<Placement::RequireExternal>;
    fake_heap_caps_reset();
    {
        Source source = payload<Source>();
        const auto original = fake_heap_caps_allocations.size();
        fake_heap_caps_reset();
        { Target converted(source); inspect(converted); }
        const auto attempts = fake_heap_caps_attempts;
        assert(attempts > 10 && fake_heap_caps_allocations.size() == original);
        for (std::size_t index=1; index<=attempts; ++index) {
            std::printf("JSON_CONVERSION_FAULT %u\n", static_cast<unsigned>(index)); std::fflush(stdout);
            fake_heap_caps_reset(); fake_heap_caps_fail_at_attempt = index;
            bool failed = false;
            try { Target converted(source); (void)converted; }
            catch (const std::bad_alloc&) { failed = true; }
            assert(failed);
            check_values(source);
            assert(fake_heap_caps_allocations.size() == original);
        }
        for (std::size_t index=1; index<=attempts; ++index) {
            fake_heap_caps_reset();
            {
                Target destination = Target::object();
                destination["preserved"] = 91;
                const auto live = fake_heap_caps_allocations.size();
                fake_heap_caps_reset(); fake_heap_caps_fail_at_attempt = index;
                bool failed = false;
                try { destination = source; }
                catch (const std::bad_alloc&) { failed = true; }
                assert(failed);
                assert(destination.is_object() && destination.size() == 1);
                assert(destination.at("preserved").template get<int>() == 91);
                check_values(source);
                assert(fake_heap_caps_allocations.size() == live);
            }
            assert(fake_heap_caps_allocations.size() == original);
        }
    }
    assert(fake_heap_caps_allocations.empty() && fake_heap_caps_sizes.empty());
}

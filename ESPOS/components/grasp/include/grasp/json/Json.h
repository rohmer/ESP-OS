#pragma once

#include "../Allocator.h"
#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if NLOHMANN_JSON_VERSION_MAJOR != 3
#error "grasp JSON integration requires nlohmann/json major version 3"
#endif

namespace grasp::json {

/// A stateless STL allocator with placement fixed in its type. nlohmann/json
/// default-constructs allocators while creating and destroying nested values;
/// a runtime allocator object cannot reliably supply a document-wide policy.
/// Failure follows grasp::Allocator: bad_alloc with exceptions, abort otherwise.
template <typename T, Placement P = Placement::Default>
class Allocator {
    static_assert(validPlacement(P), "Choose a valid Grasp JSON placement");
    static_assert(std::is_object_v<T> && !std::is_array_v<T>);
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>);

public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using propagate_on_container_copy_assignment = std::true_type;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    using is_always_equal = std::true_type;

    template <typename U>
    struct rebind { using other = Allocator<U, P>; };

    constexpr Allocator() noexcept = default;
    template <typename U>
    constexpr Allocator(const Allocator<U, P>&) noexcept {}

    [[nodiscard]] constexpr Placement placement() const noexcept { return P; }
    [[nodiscard]] constexpr size_type max_size() const noexcept {
        return grasp::Allocator<T>{P}.max_size();
    }
    [[nodiscard]] T* allocate(size_type count) {
        return grasp::Allocator<T>{P}.allocate(count);
    }
    void deallocate(T* pointer, size_type count) noexcept {
        grasp::Allocator<T>{P}.deallocate(pointer, count);
    }
    [[nodiscard]] constexpr Allocator select_on_container_copy_construction() const noexcept {
        return {};
    }
};

template <typename T, Placement P, typename U, Placement Q>
[[nodiscard]] constexpr bool operator==(const Allocator<T, P>&, const Allocator<U, Q>&) noexcept {
    return P == Q;
}

/// JSON-owned strings, including object keys and dump() results. Short strings
/// may use their containing object's inline storage instead of an allocation.
template <Placement P = Placement::Default>
using String = std::basic_string<char, std::char_traits<char>, Allocator<char, P>>;

/// Storage underlying nlohmann's binary_t, with the same placement as the DOM.
template <Placement P = Placement::Default>
using Binary = std::vector<std::uint8_t, Allocator<std::uint8_t, P>>;

namespace Detail {
// Compare by view so std::string and strings with Grasp allocators can both be
// object keys, without allocating temporary keys during heterogeneous lookup.
struct StringLess {
    using is_transparent = void;
    [[nodiscard]] bool operator()(std::string_view left, std::string_view right) const noexcept {
        return left < right;
    }
};

template <typename Key, typename Value, typename Compare, typename A>
using Object = std::map<Key, Value, StringLess, A>;

template <typename A>
struct IsJsonAllocator : std::false_type {};
template <typename T, Placement P>
struct IsJsonAllocator<Allocator<T, P>> : std::true_type {};
template <typename Container, typename = void>
struct UsesJsonAllocator : std::false_type {};
template <typename Container>
struct UsesJsonAllocator<Container, std::void_t<typename Container::allocator_type>>
    : IsJsonAllocator<typename Container::allocator_type> {};
} // namespace Detail

// nlohmann 3.12 otherwise treats a foreign binary container as an array during
// cross-specialization conversion. ADL selects this more specific overload
// when a Grasp JSON allocator is involved, retaining bytes and subtype while
// allocating every destination buffer through the destination's own policy.
template <typename TargetJson, typename SourceBinary>
    requires (!std::is_same_v<typename TargetJson::binary_t,
                  ::nlohmann::byte_container_with_subtype<SourceBinary>> &&
              (Detail::UsesJsonAllocator<SourceBinary>::value ||
               Detail::UsesJsonAllocator<typename TargetJson::binary_t::container_type>::value))
void to_json(TargetJson& target,
             const ::nlohmann::byte_container_with_subtype<SourceBinary>& source)
{
    using TargetBinary = typename TargetJson::binary_t::container_type;
    TargetBinary bytes(source.begin(), source.end());
    // Allocate the empty binary value during construction. The upstream static
    // binary() factory sets its type before allocating, leaving an invalid
    // temporary on OOM; this construction keeps exception cleanup well-formed.
    TargetJson converted(TargetJson::value_t::binary);
    converted.get_binary() = typename TargetJson::binary_t(std::move(bytes));
    if (source.has_subtype()) converted.get_binary().set_subtype(source.subtype());
    target = std::move(converted);
}

namespace Detail {
template <Placement P>
struct Policy {
    template <typename T>
    using BoundAllocator = Allocator<T, P>;
    using Document = ::nlohmann::basic_json<Object, std::vector, String<P>, bool,
        std::int64_t, std::uint64_t, double, BoundAllocator,
        ::nlohmann::adl_serializer, Binary<P>>;
};
} // namespace Detail

/// A nlohmann JSON value whose objects, arrays, keys, strings, binary storage and
/// serialized strings allocate through Grasp with one compile-time placement.
/// nlohmann's private parser stacks and exception text keep upstream allocation
/// behavior. The root value itself may live on the stack. No global or
/// thread-local placement state and no caller-owned allocator lifetime is needed.
/// Syntax errors may be handled with parse(input, nullptr, false)/is_discarded();
/// this does not turn allocator OOM into a recoverable error without exceptions.
template <Placement P = Placement::Default>
using Document = typename Detail::Policy<P>::Document;

using Json = Document<>;

} // namespace grasp::json

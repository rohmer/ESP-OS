#include <Grasp.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace {

struct Tracker {
    static inline int constructed = 0;
    static inline int destroyed = 0;

    explicit Tracker(int initial) noexcept : value(initial) {
        ++constructed;
    }

    ~Tracker() noexcept {
        ++destroyed;
    }

    int value;
};

struct MoveOnly {
    explicit MoveOnly(int initial) noexcept : value(initial) {}
    MoveOnly(const MoveOnly &) = delete;
    MoveOnly &operator=(const MoveOnly &) = delete;
    MoveOnly(MoveOnly &&) noexcept = default;
    MoveOnly &operator=(MoveOnly &&) noexcept = default;
    ~MoveOnly() noexcept = default;

    int value;
};

struct alignas(64) AlignedObject {
    explicit AlignedObject(std::uint32_t initial) noexcept : value(initial) {}
    ~AlignedObject() noexcept = default;

    std::uint32_t value;
};

struct TwoBytes {
    std::uint16_t value;
};

static_assert(!std::is_copy_constructible_v<grasp::UniquePtr<MoveOnly>>);
static_assert(std::is_move_constructible_v<grasp::UniquePtr<MoveOnly>>);

} // namespace

int main() {
    Tracker::constructed = 0;
    Tracker::destroyed = 0;

    auto *rawTrackers = grasp::allocateArray<Tracker>(4, grasp::Placement::Internal);
    assert(rawTrackers != nullptr);
    assert(Tracker::constructed == 0);
    grasp::free(rawTrackers);
    assert(Tracker::destroyed == 0);

    assert(grasp::allocateArray<int>(0) == nullptr);
    const auto overflowingCount = (std::numeric_limits<std::size_t>::max() / sizeof(TwoBytes)) + 1;
    assert(grasp::allocateArray<TwoBytes>(overflowingCount) == nullptr);

    auto *tracker = grasp::create<Tracker>(grasp::Placement::Internal, 41);
    assert(tracker != nullptr);
    assert(tracker->value == 41);
    assert(Tracker::constructed == 1);
    assert(Tracker::destroyed == 0);
    grasp::destroy(tracker);
    assert(Tracker::destroyed == 1);
    grasp::destroy<Tracker>(nullptr);

    auto *aligned = grasp::create<AlignedObject>(grasp::Placement::Internal, 77U);
    assert(aligned != nullptr);
    assert(reinterpret_cast<std::uintptr_t>(aligned) % alignof(AlignedObject) == 0);
    assert(aligned->value == 77U);
    grasp::destroy(aligned);

    auto first = grasp::makeUnique<MoveOnly>(grasp::Placement::Default, 123);
    assert(first);
    assert(first->value == 123);
    auto second = std::move(first);
    assert(!first);
    assert(second);
    assert(second->value == 123);

    {
        auto ownedTracker = grasp::makeUnique<Tracker>(grasp::Placement::Internal, 88);
        assert(ownedTracker);
        assert(Tracker::constructed == 2);
        assert(ownedTracker->value == 88);
    }
    assert(Tracker::destroyed == 2);

    assert(grasp::allocateArray<int>(8, grasp::Placement::RequireExternal) == nullptr);
    assert(grasp::create<Tracker>(grasp::Placement::RequireExternal, 5) == nullptr);
    auto unavailable = grasp::makeUnique<Tracker>(grasp::Placement::RequireExternal, 6);
    assert(!unavailable);
    assert(Tracker::constructed == 2);

    return 0;
}

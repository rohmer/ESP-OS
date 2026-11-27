#pragma once

#include <grasp/freertos/BinarySemaphore.h>
#include <grasp/freertos/CountingSemaphore.h>
#include <grasp/freertos/Mutex.h>
#include <grasp/freertos/Queue.h>
#include <grasp/freertos/Task.h>
#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <utility>

namespace grasp_adversarial {
using namespace grasp::FreeRTOS;
using grasp::Placement;
inline unsigned checks = 0;
#define GRASP_VERIFY(condition) do { ++::grasp_adversarial::checks; assert(condition); } while (false)

template<class T> concept CanQueue = requires { typename Queue<T>; };
struct NonTrivial { ~NonTrivial() {} };
static_assert(CanQueue<int>);
static_assert(!CanQueue<const int>);
static_assert(!CanQueue<volatile int>);
static_assert(!CanQueue<int[2]>);
static_assert(!CanQueue<NonTrivial>);

inline void taskBody(void *) {}

inline void noLeaks() {
    GRASP_VERIFY(fake_task_live_count == 0);
#if defined(ESP_PLATFORM)
    GRASP_VERIFY(fake_heap_caps_allocations.empty());
    GRASP_VERIFY(fake_heap_caps_sizes.empty());
#endif
}

inline void cleanFakes() {
    noLeaks();
    fake_task_reset();
    fake_queue_reset();
    fake_semaphore_reset();
#if defined(ESP_PLATFORM)
    fake_heap_caps_reset();
#endif
}

inline void stackAndInvalidInputs() {
    cleanFakes();
    TaskStack stack;
    GRASP_VERIFY(!stack);
    GRASP_VERIFY(!stack.allocate(0));
    GRASP_VERIFY(!stack.allocate(std::numeric_limits<std::size_t>::max()));
    GRASP_VERIFY(!stack.allocate(64, static_cast<Placement>(255)));
    GRASP_VERIFY(stack.allocate(1001, Placement::Internal));
    GRASP_VERIFY(stack.sizeBytes() == 1001);
    GRASP_VERIFY(stack.allocatedBytes() == 1004);
    GRASP_VERIFY(reinterpret_cast<std::uintptr_t>(stack.data()) % portBYTE_ALIGNMENT == 0);
    auto *address = stack.data();
    TaskStack moved{std::move(stack)};
    GRASP_VERIFY(!stack && moved.data() == address);
    stack = std::move(moved);
    GRASP_VERIFY(!moved && stack.data() == address);
    // This self-move is the behavior under test, not an accidental assignment.
#if defined(__GNUC__) && __GNUC__ >= 15
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wself-move"
#endif
    stack = std::move(stack);
#if defined(__GNUC__) && __GNUC__ >= 15
#pragma GCC diagnostic pop
#endif
    GRASP_VERIFY(stack.data() == address);
    stack.reset();
    stack.reset();
    GRASP_VERIFY(!stack && stack.depth() == 0 && stack.sizeBytes() == 0);

    std::size_t rounded{};
    configSTACK_DEPTH_TYPE depth{};
    GRASP_VERIFY(!Detail::roundStackBytes(0, rounded, depth));
    GRASP_VERIFY(!Detail::roundStackBytes(std::numeric_limits<std::size_t>::max(), rounded, depth));
#if defined(ESP_PLATFORM)
    if constexpr (sizeof(std::size_t) > sizeof(configSTACK_DEPTH_TYPE)) {
        GRASP_VERIFY(!Detail::roundStackBytes(
            static_cast<std::size_t>(std::numeric_limits<configSTACK_DEPTH_TYPE>::max()) + 1,
            rounded, depth));
    }
#endif

    TaskConfig config{.stackBytes = 2048, .stackPlacement = Placement::Internal};
    GRASP_VERIFY(!Task::create(nullptr, nullptr, config));
    config.name = nullptr;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.name = "invalid";
    config.stackBytes = 0;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.stackBytes = std::numeric_limits<std::size_t>::max();
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.stackBytes = 2048;
    config.stackPlacement = static_cast<Placement>(255);
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.stackPlacement = Placement::Internal;
    config.priority = configMAX_PRIORITIES;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.priority = 1;
    config.affinity = -2;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
    config.affinity = configNUMBER_OF_CORES;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
#if !defined(ESP_PLATFORM)
    config.affinity = 0;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, config));
#endif
    GRASP_VERIFY(fake_task_create_calls == 0);

    GRASP_VERIFY(!Queue<int>::create({.length = 0}));
    GRASP_VERIFY(!Queue<int>::create({.length = std::numeric_limits<std::size_t>::max()}));
    GRASP_VERIFY(!Queue<int>::create({.length = 8, .storagePlacement = static_cast<Placement>(255)}));
    GRASP_VERIFY(!Queue<int>::create({.length = 8, .usage = static_cast<QueueUsage>(255)}));
    for (const auto policy : {Placement::Default, Placement::PreferExternal, Placement::RequireExternal}) {
        GRASP_VERIFY(!Queue<int>::create({.length = 8, .storagePlacement = policy,
                                          .usage = QueueUsage::IsrAccessible}));
    }
    GRASP_VERIFY(fake_queue_create_calls == 0);
    GRASP_VERIFY(!CountingSemaphore::create(0));
    GRASP_VERIFY(!CountingSemaphore::create(2, 3));
    if constexpr (sizeof(std::size_t) > sizeof(UBaseType_t)) {
        GRASP_VERIFY(!CountingSemaphore::create(
            static_cast<std::size_t>(std::numeric_limits<UBaseType_t>::max()) + 1));
    }
    GRASP_VERIFY(fake_semaphore_counting_create_calls == 0);
    noLeaks();
}

inline void creationFailures() {
    cleanFakes();
    fake_task_create_fail = true;
    GRASP_VERIFY(!Task::create(taskBody, nullptr, {.stackBytes = 1024}));
    GRASP_VERIFY(fake_task_create_calls == 1 && fake_task_delete_calls == 0);
    noLeaks();
    fake_task_create_fail = false;

    fake_queue_fail_create = true;
    GRASP_VERIFY(!Queue<int>::create({.length = 4}));
    GRASP_VERIFY(fake_queue_create_calls == 1 && fake_queue_delete_calls == 0);
    noLeaks();
    fake_queue_fail_create = false;

    fake_semaphore_fail_create = true;
    GRASP_VERIFY(!Mutex::create());
    GRASP_VERIFY(!RecursiveMutex::create());
    GRASP_VERIFY(!BinarySemaphore::create());
    GRASP_VERIFY(!CountingSemaphore::create(3, 2));
    GRASP_VERIFY(fake_semaphore_delete_calls == 0);
    GRASP_VERIFY(fake_semaphore_mutex_create_calls == 1);
    GRASP_VERIFY(fake_semaphore_recursive_create_calls == 1);
    GRASP_VERIFY(fake_semaphore_binary_create_calls == 1);
    GRASP_VERIFY(fake_semaphore_counting_create_calls == 1);
    noLeaks();

#if defined(ESP_PLATFORM)
    // Exact-step failures cover first allocation and cleanup after the second
    // allocation fails, without allowing fallback to mask a failed request.
    for (const std::size_t step : {1u, 2u}) {
        cleanFakes();
        fake_heap_caps_fail_at_attempt = step;
        GRASP_VERIFY(!Task::create(taskBody, nullptr,
            {.stackBytes = 1024, .stackPlacement = Placement::Internal}));
        GRASP_VERIFY(fake_heap_caps_attempts == step);
        GRASP_VERIFY(fake_task_create_calls == 0);
        noLeaks();

        cleanFakes();
        fake_heap_caps_fail_at_attempt = step;
        GRASP_VERIFY(!Queue<int>::create({.length = 4, .storagePlacement = Placement::Internal}));
        GRASP_VERIFY(fake_heap_caps_attempts == step);
        GRASP_VERIFY(fake_queue_create_calls == 0);
        noLeaks();
    }
    cleanFakes();
    fake_heap_caps_fail_internal = true;
    GRASP_VERIFY(!Mutex::create());
    GRASP_VERIFY(!RecursiveMutex::create());
    GRASP_VERIFY(!BinarySemaphore::create());
    GRASP_VERIFY(!CountingSemaphore::create(3, 2));
    GRASP_VERIFY(fake_semaphore_mutex_create_calls == 0);
    GRASP_VERIFY(fake_semaphore_recursive_create_calls == 0);
    GRASP_VERIFY(fake_semaphore_binary_create_calls == 0);
    GRASP_VERIFY(fake_semaphore_counting_create_calls == 0);
    noLeaks();
#endif
}

inline void minimumTaskStack() {
    cleanFakes();
#if defined(ESP_PLATFORM)
    constexpr auto minimumBytes = static_cast<std::size_t>(configMINIMAL_STACK_SIZE);
#else
    constexpr auto minimumBytes = static_cast<std::size_t>(configMINIMAL_STACK_SIZE) * sizeof(StackType_t);
#endif
    static_assert(minimumBytes > 1);
    for (const auto bytes : {std::size_t{1}, minimumBytes - 1}) {
        GRASP_VERIFY(!Task::create(taskBody, nullptr, {.stackBytes = bytes}));
        GRASP_VERIFY(fake_task_create_calls == 0);
#if defined(ESP_PLATFORM)
        GRASP_VERIFY(fake_heap_caps_attempts == 0);
#endif
        noLeaks();
    }
    {
        auto task = Task::create(taskBody, nullptr, {.stackBytes = minimumBytes});
        GRASP_VERIFY(task);
        GRASP_VERIFY(task.stackSizeBytes() == minimumBytes);
        GRASP_VERIFY(fake_task_last_stack_depth == configMINIMAL_STACK_SIZE);
    }
    noLeaks();
    {
        auto task = Task::create(taskBody, nullptr, {.stackBytes = minimumBytes + 1});
        GRASP_VERIFY(task);
        GRASP_VERIFY(task.stackSizeBytes() == minimumBytes + 1);
#if defined(ESP_PLATFORM)
        GRASP_VERIFY(fake_task_last_stack_depth == minimumBytes + sizeof(StackType_t));
#else
        GRASP_VERIFY(fake_task_last_stack_depth == configMINIMAL_STACK_SIZE + 1);
#endif
    }
    noLeaks();
    {
        // The raw owner remains useful independently of task creation.
        TaskStack raw(1);
        GRASP_VERIFY(raw && raw.sizeBytes() == 1);
    }
    noLeaks();
}

template<class HandleOwner, class Factory>
inline void ownership(Factory create) {
    auto original = create();
    auto replacement = create();
    GRASP_VERIFY(original && replacement);
    const auto originalHandle = original.handle();
    GRASP_VERIFY(replacement.handle() != originalHandle);
    HandleOwner moved{std::move(original)};
    GRASP_VERIFY(!original && moved.handle() == originalHandle);
    replacement = std::move(moved);
    GRASP_VERIFY(!moved && replacement.handle() == originalHandle);
    // This self-move is the behavior under test, not an accidental assignment.
#if defined(__GNUC__) && __GNUC__ >= 15
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wself-move"
#endif
    replacement = std::move(replacement);
#if defined(__GNUC__) && __GNUC__ >= 15
#pragma GCC diagnostic pop
#endif
    GRASP_VERIFY(replacement.handle() == originalHandle);
    replacement.reset();
    replacement.reset();
    GRASP_VERIFY(!replacement && replacement.handle() == nullptr);
}

inline void queueBoundaries() {
    auto queue = Queue<unsigned>::create({.length = 3, .storagePlacement = Placement::Internal,
                                         .usage = QueueUsage::IsrAccessible});
    GRASP_VERIFY(queue);
    unsigned out{};
    GRASP_VERIFY(!queue.receive(out));
    for (unsigned i = 0; i < 3; ++i) GRASP_VERIFY(queue.send(i));
    GRASP_VERIFY(!queue.send(99));
    for (unsigned i = 0; i < 12; ++i) {
        GRASP_VERIFY(queue.receiveFromISR(out));
        GRASP_VERIFY(out == i);
        GRASP_VERIFY(queue.sendFromISR(i + 3));
    }
    for (unsigned i = 12; i < 15; ++i) {
        GRASP_VERIFY(queue.receive(out));
        GRASP_VERIFY(out == i);
    }
    GRASP_VERIFY(!queue.receiveFromISR(out));
    queue.reset();
    const auto sends = fake_queue_send_calls;
    const auto receives = fake_queue_receive_calls;
    GRASP_VERIFY(!queue.send(1));
    GRASP_VERIFY(!queue.receive(out));
    GRASP_VERIFY(!queue.sendFromISR(1));
    GRASP_VERIFY(!queue.receiveFromISR(out));
    GRASP_VERIFY(fake_queue_send_calls == sends && fake_queue_receive_calls == receives);

    auto taskQueue = Queue<unsigned>::create({.length = 2});
    const auto isrSends = fake_queue_send_from_isr_calls;
    const auto isrReceives = fake_queue_receive_from_isr_calls;
    GRASP_VERIFY(!taskQueue.sendFromISR(1));
    GRASP_VERIFY(!taskQueue.receiveFromISR(out));
    GRASP_VERIFY(fake_queue_send_from_isr_calls == isrSends);
    GRASP_VERIFY(fake_queue_receive_from_isr_calls == isrReceives);
}

inline void semaphoreBoundaries() {
    auto binary = BinarySemaphore::create();
    GRASP_VERIFY(binary && !binary.tryTake());
    GRASP_VERIFY(binary.giveFromISR());
    GRASP_VERIFY(!binary.give());
    GRASP_VERIFY(binary.takeFromISR());
    GRASP_VERIFY(!binary.takeFromISR());
    auto counting = CountingSemaphore::create(4, 4);
    GRASP_VERIFY(counting && !counting.give());
    for (unsigned i = 0; i < 4; ++i) GRASP_VERIFY(counting.tryTake());
    GRASP_VERIFY(!counting.takeFromISR());
    for (unsigned i = 0; i < 4; ++i) GRASP_VERIFY(counting.giveFromISR());
    GRASP_VERIFY(!counting.giveFromISR());
    auto mutex = Mutex::create();
    GRASP_VERIFY(mutex.lock(7));
    GRASP_VERIFY(fake_semaphore_last_ticks_to_wait == 7);
    GRASP_VERIFY(!mutex.tryLock());
    mutex.unlock();
    auto recursive = RecursiveMutex::create();
    for (unsigned i = 0; i < 16; ++i) GRASP_VERIFY(recursive.lock());
    for (unsigned i = 0; i < 16; ++i) recursive.unlock();
    GRASP_VERIFY(recursive.handle()->depth == 0);
}

inline void remoteTaskRetirement() {
#if defined(ESP_PLATFORM)
    // Model delayed cross-core suspension delivery. The adapter must keep the
    // static stack/TCB alive until the target is no longer executing anywhere.
    for (BaseType_t core = 0; core < configNUMBER_OF_CORES; ++core) {
        for (unsigned yields = 1; yields <= 8; ++yields) {
            cleanFakes();
            auto task = Task::create(taskBody, nullptr, {.stackBytes = 2048, .affinity = core});
            GRASP_VERIFY(task);
            fake_task_running_core = core;
            fake_task_running_yields = yields;
            task.reset();
            GRASP_VERIFY(fake_task_yield_calls == yields);
            GRASP_VERIFY(fake_task_suspend_calls == 1 && fake_task_delete_calls == 1);
            GRASP_VERIFY(!fake_task_deleted_while_running);
            noLeaks();
        }
    }
#endif
}

inline int run(int argc, char **argv) {
    // Invoked only under the CTest death-test wrapper. The parent must not keep
    // executing after reset() is called by its own owned FreeRTOS task.
    if (argc == 2 && argv[1][0] == 's') {
        auto self = Task::create(taskBody, nullptr, {.stackBytes = 1024});
        GRASP_VERIFY(self);
        fake_task_current_handle = self.handle();
        std::puts("GRASP_EXPECTED_SELF_RESET_BEGIN");
        std::fflush(stdout);
        self.reset();
        std::puts("GRASP_SELF_RESET_RETURNED");
        return 0;
    }

    stackAndInvalidInputs();
    minimumTaskStack();
    creationFailures();
    cleanFakes();
    queueBoundaries();
    semaphoreBoundaries();
    noLeaks();
    remoteTaskRetirement();

    cleanFakes();
    {
        auto unpinned = Task::create(taskBody, nullptr, {.stackBytes = 1024});
        GRASP_VERIFY(unpinned);
#if defined(ESP_PLATFORM)
        GRASP_VERIFY(fake_task_last_affinity == tskNO_AFFINITY);
#endif
    }
    noLeaks();

    // Repeated replacement/destruction catches retained control blocks, stacks,
    // queue storage, duplicate deletion and broken move ownership.
    for (unsigned cycle = 0; cycle < 1000; ++cycle) {
        cleanFakes();
        ownership<Task>([] { return Task::create(taskBody, nullptr, {.stackBytes = 1025}); });
        GRASP_VERIFY(fake_task_create_calls == 2 && fake_task_delete_calls == 2);
        GRASP_VERIFY(!fake_task_deleted_while_running);
        ownership<Queue<int>>([] { return Queue<int>::create({.length = 5}); });
        GRASP_VERIFY(fake_queue_create_calls == 2 && fake_queue_delete_calls == 2);
        ownership<Mutex>([] { return Mutex::create(); });
        ownership<RecursiveMutex>([] { return RecursiveMutex::create(); });
        ownership<BinarySemaphore>([] { return BinarySemaphore::create(); });
        ownership<CountingSemaphore>([] { return CountingSemaphore::create(5, 2); });
        GRASP_VERIFY(fake_semaphore_delete_calls == 8);
        noLeaks();
    }
    std::printf("FreeRTOS adversarial checks: %u\n", checks);
    return 0;
}

#undef GRASP_VERIFY
} // namespace grasp_adversarial

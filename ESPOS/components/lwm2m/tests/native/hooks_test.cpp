#include "WakaamaHooks.h"
#include <liblwm2m.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>

extern "C" {
std::uint8_t coap_block1_handler(lwm2m_block_data_t**, const char*, const std::uint8_t*, std::size_t,
    std::uint16_t, std::uint32_t, bool, std::uint8_t**, std::size_t*);
std::uint8_t coap_block2_handler(lwm2m_block_data_t**, std::uint16_t, const std::uint8_t*, std::size_t,
    std::uint16_t, std::uint32_t, bool, std::uint8_t**, std::size_t*);
void block1_delete(lwm2m_block_data_t**, char*);
void block2_delete(lwm2m_block_data_t**, std::uint16_t);
}

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) {
        std::fprintf(stderr, "LWM2M_HOOKS_FAILED line=%u checks=%u\n", line, checks);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
using lwm2m::detail::AllocationBudget;
using lwm2m::detail::EngineScope;

void budgets() {
    CHECK(lwm2m_malloc(8) == nullptr); // No unaccounted global allocation.
    AllocationBudget budget;
    budget.limitBytes = 4096;
    budget.limitBlocks = 2;
    {
        EngineScope scope(budget);
        CHECK(scope.acquired());
        EngineScope nested(budget);
        CHECK(!nested.acquired());
        const auto initialFailures = budget.failures;
        CHECK(!lwm2m_malloc(0));
        CHECK(!lwm2m_malloc(std::numeric_limits<std::size_t>::max()));
        CHECK(budget.failures == initialFailures + 2 && !budget.usedBytes);
        auto* a = static_cast<unsigned char*>(lwm2m_malloc(17));
        CHECK(a && reinterpret_cast<std::uintptr_t>(a) % alignof(std::max_align_t) == 0);
        for (unsigned i = 0; i < 17; ++i) CHECK(a[i] == 0);
        auto* b = lwm2m_strdup("hello");
        CHECK(b && std::strcmp(b, "hello") == 0);
        CHECK(budget.usedBlocks == 2 && budget.usedBytes > 23);
        CHECK(!lwm2m_malloc(1));
        CHECK(!lwm2m_malloc(4096));
        const auto peak = budget.peakBytes;
        lwm2m_free(a);
        CHECK(budget.usedBlocks == 1 && budget.usedBytes < peak);
        lwm2m_free(b);
        CHECK(!budget.usedBlocks && !budget.usedBytes && budget.peakBytes == peak);
        lwm2m_free(nullptr);
        CHECK(lwm2m_strncmp("abc", "abd", 2) == 0);
        CHECK(lwm2m_strcasecmp("aBcD", "AbCd") == 0);
        CHECK(lwm2m_strcasecmp("abc", "abcd") < 0);
    }
    CHECK(!lwm2m_malloc(8));
    AllocationBudget empty;
    {
        EngineScope scope(empty);
        CHECK(scope.acquired() && !lwm2m_malloc(1));
        CHECK(empty.failures == 1 && !empty.usedBytes);
    }
    AllocationBudget external;
    external.limitBytes = 4096;
    external.placement = grasp::Placement::RequireExternal;
    {
        EngineScope scope(external);
        CHECK(scope.acquired());
        CHECK(!lwm2m_malloc(32)); // Native Grasp has no external RAM provider.
        CHECK(!external.usedBlocks && !external.usedBytes && external.failures == 1);
    }
}

void concurrency() {
    AllocationBudget first, second;
    first.limitBytes = second.limitBytes = 4096;
    std::atomic<bool> blocked{false};
    {
        EngineScope outer(first);
        CHECK(outer.acquired());
        std::thread contender([&] {
            EngineScope inner(second);
            blocked.store(!inner.acquired(), std::memory_order_release);
        });
        contender.join();
        CHECK(blocked.load(std::memory_order_acquire));
    }
    EngineScope after(second);
    CHECK(after.acquired());
}

void contextOwnership() {
    AllocationBudget budget;
    budget.limitBytes = 65536;
    std::srand(12345);
    const auto first = std::rand();
    const auto second = std::rand();
    std::srand(12345);
    CHECK(std::rand() == first);
    for (unsigned cycle = 0; cycle < 256; ++cycle) {
        EngineScope scope(budget);
        CHECK(scope.acquired());
        auto* context = lwm2m_init(nullptr);
        CHECK(context && budget.usedBytes && budget.usedBlocks);
        lwm2m_close(context);
        CHECK(!budget.usedBytes && !budget.usedBlocks);
    }
    CHECK(std::rand() == second); // Vendor init cannot reseed libc rand.
}

void tlv() {
    AllocationBudget budget;
    budget.limitBytes = 65536;
    EngineScope scope(budget);
    CHECK(scope.acquired());
    const std::array<std::uint8_t, 3> wire{0xc1, 1, 42};
    lwm2m_data_t* data = nullptr;
    auto count = lwm2m_data_parse(nullptr, wire.data(), wire.size(), LWM2M_CONTENT_TLV, &data);
    CHECK(count == 1 && data && data->id == 1);
    std::int64_t integer = 0;
    CHECK(lwm2m_data_decode_int(data, &integer) && integer == 42);
    lwm2m_data_free(count, data);
    CHECK(!budget.usedBytes && !budget.usedBlocks);
    std::uint32_t random = 0x3ab18490u;
    std::array<std::uint8_t, 64> input{};
    for (unsigned trial = 0; trial < 20000; ++trial) {
        random ^= random << 13; random ^= random >> 17; random ^= random << 5;
        const auto length = random % input.size() + 1;
        for (std::size_t i = 0; i < length; ++i) {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            input[i] = static_cast<std::uint8_t>(random);
        }
        data = nullptr;
        count = lwm2m_data_parse(nullptr, input.data(), length, LWM2M_CONTENT_TLV, &data);
        if (count > 0) lwm2m_data_free(count, data);
        CHECK(!budget.usedBytes && !budget.usedBlocks);
    }
}

void blockFailures() {
    AllocationBudget budget;
    budget.limitBytes = 65536;
    EngineScope scope(budget);
    CHECK(scope.acquired());
    char uri[] = "/3300/0/5700";
    std::array<std::uint8_t, 32> input{};
    for (unsigned i = 0; i < input.size(); ++i) input[i] = static_cast<std::uint8_t>(i);
    lwm2m_block_data_t* head = nullptr;
    std::uint8_t* output = nullptr;
    std::size_t length = 0;
    // Independently fail metadata, URI duplication and initial payload. A
    // partially constructed block must never become a retained broken entry.
    for (std::size_t stage = 0; stage < 3; ++stage) {
        budget.limitBlocks = stage;
        CHECK(coap_block1_handler(&head, uri, input.data(), input.size(), 32, 0, true,
            &output, &length) == COAP_500_INTERNAL_SERVER_ERROR);
        CHECK(!head && !budget.usedBytes && !budget.usedBlocks);
    }
    budget.limitBlocks = 1024;
    CHECK(coap_block1_handler(&head, uri, input.data(), input.size(), 32, 0, true,
        &output, &length) == COAP_231_CONTINUE);
    CHECK(head && head->blockBufferSize == input.size() && head->blockNum == 0);
    const auto retainedBytes = budget.usedBytes;
    const auto retainedBlocks = budget.usedBlocks;
    const auto* retained = head->blockBuffer;
    budget.limitBlocks = retainedBlocks;
    CHECK(coap_block1_handler(&head, uri, input.data(), 3, 32, 1, false,
        &output, &length) == COAP_500_INTERNAL_SERVER_ERROR);
    CHECK(head->blockBuffer == retained && head->blockBufferSize == 32 && head->blockNum == 0);
    CHECK(budget.usedBytes == retainedBytes && budget.usedBlocks == retainedBlocks);
    CHECK(std::equal(input.begin(), input.end(), head->blockBuffer));
    CHECK(coap_block1_handler(&head, uri, input.data(), 3, 32, 0, false,
        &output, &length) == COAP_500_INTERNAL_SERVER_ERROR);
    CHECK(head->blockBuffer == retained && head->blockBufferSize == 32 && head->blockNum == 0);
    budget.limitBlocks = 1024;
    CHECK(coap_block1_handler(&head, uri, input.data(), 3, 32, 3, false,
        &output, &length) == COAP_408_REQ_ENTITY_INCOMPLETE);
    CHECK(head->blockBuffer == retained && head->blockBufferSize == 32);
    CHECK(coap_block1_handler(&head, uri, input.data(), 3, 32, 1, false,
        &output, &length) == COAP_NO_ERROR);
    CHECK(length == 35 && output == head->blockBuffer && head->blockNum == 1);
    CHECK(std::equal(input.begin(), input.end(), output));
    CHECK(std::equal(input.begin(), input.begin() + 3, output + 32));
    block1_delete(&head, uri);
    CHECK(!head && !budget.usedBytes && !budget.usedBlocks);
    CHECK(coap_block1_handler(&head, uri, input.data(), std::numeric_limits<std::size_t>::max(), 32, 0, true,
        &output, &length) == COAP_413_ENTITY_TOO_LARGE);
    CHECK(!head && !budget.usedBytes);
    CHECK(coap_block1_handler(&head, uri, nullptr, 0, 16, 0, false,
        &output, &length) == COAP_NO_ERROR);
    CHECK(head && length == 0 && output);
    block1_delete(&head, uri);
    CHECK(!head && !budget.usedBytes && !budget.usedBlocks);
    // Block2 shares the same assembler but has no duplicated URI allocation.
    for (std::size_t stage = 0; stage < 2; ++stage) {
        budget.limitBlocks = stage;
        CHECK(coap_block2_handler(&head, 123, input.data(), input.size(), 32, 0, true,
            &output, &length) == COAP_500_INTERNAL_SERVER_ERROR);
        CHECK(!head && !budget.usedBytes && !budget.usedBlocks);
    }
    budget.limitBlocks = 1024;
    CHECK(coap_block2_handler(&head, 123, input.data(), input.size(), 32, 0, false,
        &output, &length) == COAP_NO_ERROR);
    CHECK(head && length == 32 && std::equal(input.begin(), input.end(), output));
    block2_delete(&head, 123);
    CHECK(!head && !budget.usedBytes && !budget.usedBlocks);
}
} // namespace
int main() {
    budgets();
    concurrency();
    contextOwnership();
    tlv();
    blockFailures();
    std::printf("LWM2M_HOOKS_OK checks=%u malformed_tlv=20000 context_cycles=256\n", checks);
}

#include "WakaamaHooks.h"
#include <liblwm2m.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
unsigned checks = 0;
#define CHECK(value) do { ++checks; if (!(value)) { std::fprintf(stderr, "TLV check failed %s:%d: %s\n", __FILE__, __LINE__, #value); std::abort(); } } while(false)
using Buffer = std::vector<std::uint8_t>;
Buffer container(std::uint8_t kind, std::uint8_t id, const Buffer& data) {
    Buffer output;
    if (data.size() < 8) output = {static_cast<std::uint8_t>(kind | data.size()), id};
    else if (data.size() < 256) output = {static_cast<std::uint8_t>(kind | 8), id, static_cast<std::uint8_t>(data.size())};
    else output = {static_cast<std::uint8_t>(kind | 16), id, static_cast<std::uint8_t>(data.size() >> 8), static_cast<std::uint8_t>(data.size())};
    output.insert(output.end(), data.begin(), data.end()); return output;
}
void parse(lwm2m::detail::AllocationBudget& budget, const Buffer& input, bool expected) {
    lwm2m_data_t* data = nullptr;
    const auto count = lwm2m_data_parse(nullptr, input.data(), input.size(), LWM2M_CONTENT_TLV, &data);
    CHECK((count > 0) == expected);
    if (count > 0) lwm2m_data_free(count, data);
    else CHECK(data == nullptr);
    CHECK(budget.usedBytes == 0 && budget.usedBlocks == 0);
}
void syntax() {
    lwm2m::detail::AllocationBudget budget; budget.limitBytes = 65536;
    lwm2m::detail::EngineScope scope(budget); CHECK(scope.acquired());
    const Buffer resource{0xc1, 1, 42}, instanceValue{0x41, 0, 42};
    const auto multiple = container(0x80, 11, instanceValue);
    const auto objectInstance = container(0, 0, multiple);
    parse(budget, resource, true); parse(budget, multiple, true); parse(budget, objectInstance, true);
    parse(budget, container(0, 0, resource), true);
    parse(budget, {}, false); parse(budget, {0xff}, false);
    for (std::size_t length = 1; length < objectInstance.size(); ++length) parse(budget, {objectInstance.begin(), objectInstance.begin() + length}, false);
    auto trailing = resource; trailing.push_back(0xff); parse(budget, trailing, false);
    auto truncatedSibling = resource; truncatedSibling.insert(truncatedSibling.end(), {0xc2, 2, 5}); parse(budget, truncatedSibling, false);
    parse(budget, {0xc8, 1, 255}, false); // 8-bit maximum declared length, truncated
    parse(budget, {0xd0, 1, 255, 255}, false); // 16-bit length cannot wrap to a short payload
    parse(budget, {0xd8, 1, 255, 255, 255}, false); // 24-bit maximum declared length
    parse(budget, {0xf8, 255, 255, 255, 255, 255}, false); // 16-bit ID plus 24-bit length
    parse(budget, container(0xc0, 7, Buffer(255, 42)), true);
    parse(budget, container(0x80, 11, resource), false); // RI children only
    parse(budget, container(0, 0, instanceValue), false); // resources, not RIs
    parse(budget, container(0, 0, objectInstance), false); // no nested object instances
    Buffer deep = resource;
    for (unsigned i = 0; i < 500; ++i) deep = container(0, 0, deep);
    CHECK(deep.size() <= 2048); parse(budget, deep, false);
    Buffer siblings;
    for (unsigned id = 0; id < 512; ++id) {
        siblings.push_back(id < 256 ? 0xc1 : 0xe1);
        if (id >= 256) siblings.push_back(static_cast<std::uint8_t>(id >> 8));
        siblings.push_back(static_cast<std::uint8_t>(id)); siblings.push_back(42);
    }
    CHECK(siblings.size() < 2048);
    lwm2m_data_t* data = nullptr;
    const auto count = lwm2m_data_parse(nullptr, siblings.data(), siblings.size(), LWM2M_CONTENT_TLV, &data);
    CHECK(count == 512 && data && data[511].id == 511);
    lwm2m_data_free(count, data); CHECK(budget.usedBytes == 0 && budget.usedBlocks == 0);
}
void allocations() {
    const Buffer resources{0xc1, 1, 42, 0xc2, 2, 1, 2, 0xc1, 3, 7};
    const auto nested = container(0, 0, container(0x80, 11, {0x41, 0, 1, 0x41, 1, 2}));
    for (const auto& input : {resources, nested}) {
        unsigned failures = 0, successes = 0;
        for (std::size_t blocks = 0; blocks < 20; ++blocks) {
            lwm2m::detail::AllocationBudget budget; budget.limitBytes = 65536; budget.limitBlocks = blocks;
            lwm2m::detail::EngineScope scope(budget); CHECK(scope.acquired());
            lwm2m_data_t* data = nullptr;
            const auto count = lwm2m_data_parse(nullptr, input.data(), input.size(), LWM2M_CONTENT_TLV, &data);
            if (count > 0) { ++successes; lwm2m_data_free(count, data); }
            else { ++failures; CHECK(data == nullptr); CHECK(budget.failures > 0); }
            CHECK(budget.usedBytes == 0 && budget.usedBlocks == 0);
        }
        CHECK(failures > 1 && successes > 1);
    }
}
}
int main() {
    syntax(); allocations(); std::printf("LWM2M_TLV_FAULT_OK checks=%u nested_containers=500 allocation_sweeps=40\n", checks);
}

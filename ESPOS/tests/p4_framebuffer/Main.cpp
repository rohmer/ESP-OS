#include "espos_keyboard/detail/DpiFramebuffer.h"
#include "FakeControl.h"
#include "esp_heap_caps.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <iostream>
#include <limits>
#include <string>
#include <type_traits>

namespace fake = p4_fake;
using fake::EventKind;
using espos::keyboard::detail::DpiFramebuffer;
static_assert(!std::is_copy_constructible_v<DpiFramebuffer> && !std::is_move_constructible_v<DpiFramebuffer>);

esp_lcd_dpi_panel_config_t config(unsigned width = 1024, unsigned height = 600)
{
    esp_lcd_dpi_panel_config_t value{};
    value.in_color_format = LCD_COLOR_FMT_RGB565;
    value.video_timing.h_size = width; value.video_timing.v_size = height;
    value.dpi_clock_freq_mhz = 51;
    return value;
}
std::size_t count(EventKind kind)
{
    return std::count_if(fake::events.begin(), fake::events.end(), [=](auto event) { return event.kind == kind; });
}
void clean()
{
    assert(fake::live_allocations() == 0 && fake::sdk_references() == 0);
    assert(!fake::freed_while_referenced && !fake::freed_unknown_pointer);
}
void* allocate(std::size_t bytes, grasp::Placement placement = grasp::Placement::RequireExternal,
               grasp::Capability capabilities = grasp::Capability::Dma, std::size_t alignment = 256)
{
    auto* pointer = grasp::allocate({.sizeBytes = bytes, .placement = placement,
        .alignment = alignment, .capabilities = capabilities});
    assert(pointer);
    return pointer;
}
void expect_delete_before_free(const void* pointer)
{
    const auto deleted = std::find_if(fake::events.begin(), fake::events.end(), [=](auto event) {
        return event.kind == EventKind::Delete && event.pointer == pointer;
    });
    const auto freed = std::find_if(fake::events.begin(), fake::events.end(), [=](auto event) {
        return event.kind == EventKind::Free && event.pointer == pointer;
    });
    assert(deleted != fake::events.end() && freed != fake::events.end() && deleted < freed);
}

void test_requirements()
{
    fake::reset();
    auto value = config();
    for (unsigned number = 0; number <= 3; ++number) {
        value.num_fbs = static_cast<uint8_t>(number);
        espos_lcd_dpi_buffer_requirements_t requirements{};
        assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK);
        assert(requirements.framebuffer_bytes == 1024 * 600 * 2);
        assert(requirements.allocation_bytes == requirements.framebuffer_bytes && requirements.alignment == 64);
        assert(requirements.count == (number ? number : 1));
    }
    value = config(3, 4); // A 6-byte row is valid; the complete 24-byte frame is DMA-aligned.
    espos_lcd_dpi_buffer_requirements_t requirements{};
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK);
    assert(requirements.framebuffer_bytes == 24 && requirements.allocation_bytes == 64);
    fake::dma_alignment(128); fake::cache_alignment(256);
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK);
    assert(requirements.alignment == 256 && requirements.allocation_bytes == 256);
    fake::dma_alignment(256); fake::cache_alignment(128);
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK && requirements.alignment == 256);
    fake::dma_alignment(1); fake::cache_alignment(0);
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK && requirements.alignment == 64);
    value.in_color_format = 0;
    value.video_timing.h_size = 8; value.video_timing.v_size = 1;
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK && requirements.framebuffer_bytes == 24);
    for (const auto format : {LCD_COLOR_FMT_YUV422_YUYV, LCD_COLOR_FMT_YUV422_YVYU,
                              LCD_COLOR_FMT_YUV422_VYUY, LCD_COLOR_FMT_YUV422_UYVY}) {
        value.in_color_format = format; value.out_color_format = LCD_COLOR_FMT_RGB565;
        assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_OK && requirements.framebuffer_bytes == 16);
    }

    for (unsigned variant = 0; variant < 12; ++variant) {
        fake::reset(); value = config();
        requirements = {11, 22, 33, 44};
        if (variant == 0) value.num_fbs = 4;
        if (variant == 1) value.video_timing.h_size = 0;
        if (variant == 2) value.video_timing.v_size = 0;
        if (variant == 3) value.in_color_format = 999;
        if (variant == 4) value.in_color_format = LCD_COLOR_FMT_RGB444;
        if (variant == 5) value = config(1, 1); // Two image bytes cannot fill a 64-bit DMA word.
        if (variant == 6) value.video_timing.h_size = value.video_timing.v_size = UINT32_MAX;
        if (variant == 7) value = config(65536, 65536); // Bridge bit-count overflow.
        if (variant == 8) value.in_color_format = LCD_COLOR_FMT_L8, value.video_timing.h_size = 7, value.video_timing.v_size = 1;
        if (variant == 9) value.out_color_format = 999;
        if (variant == 10) value.out_color_format = LCD_COLOR_FMT_YUV422_YUYV;
        if (variant == 11) value.in_color_format = LCD_COLOR_FMT_YUV422_YUYV; // Default output would also be YUV.
        assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_ERR_INVALID_ARG);
        assert(requirements.framebuffer_bytes == 11 && requirements.allocation_bytes == 22 &&
               requirements.alignment == 33 && requirements.count == 44);
        assert(fake::requests.empty() && fake::create_calls() == 0);
    }
    fake::reset(); value = config();
    assert(espos_lcd_dpi_get_buffer_requirements(nullptr, &requirements) == ESP_ERR_INVALID_ARG);
    assert(espos_lcd_dpi_get_buffer_requirements(&value, nullptr) == ESP_ERR_INVALID_ARG);
    fake::fail(fake::Failure::CacheAlignment, ESP_FAIL);
    assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_FAIL);
    fake::fail(fake::Failure::CacheAlignment, ESP_OK);
    for (const bool bad_cache : {false, true}) {
        fake::dma_alignment(bad_cache ? 64 : 3); fake::cache_alignment(bad_cache ? 3 : 64);
        assert(espos_lcd_dpi_get_buffer_requirements(&value, &requirements) == ESP_ERR_INVALID_STATE);
    }
    clean();
}

void test_validation()
{
    fake::reset();
    auto value = config(3, 4);
    auto* pointer = allocate(256);
    espos_lcd_dpi_buffer_t descriptor{pointer, 256};
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 1) == ESP_OK);
    assert(espos_lcd_dpi_validate_buffers(&value, nullptr, 1) == ESP_ERR_INVALID_ARG);
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 0) == ESP_ERR_INVALID_ARG);
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 2) == ESP_ERR_INVALID_ARG);
    const std::array<espos_lcd_dpi_buffer_t, 6> invalid{{
        {nullptr, 256}, {pointer, 23}, {pointer, 63},
        {static_cast<unsigned char*>(pointer) + 1, 128}, {pointer, 320},
        {reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() & ~std::uintptr_t(63)), 64}}};
    for (const auto& buffer : invalid)
        assert(espos_lcd_dpi_validate_buffers(&value, &buffer, 1) == ESP_ERR_INVALID_ARG);
    fake::dma_accessible(false);
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 1) == ESP_ERR_INVALID_ARG);
    fake::dma_accessible(true);
    fake::line_alignment(512);
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 1) == ESP_ERR_INVALID_ARG);
    fake::line_alignment(3);
    assert(espos_lcd_dpi_validate_buffers(&value, &descriptor, 1) == ESP_ERR_INVALID_ARG);
    fake::line_alignment(64);
    for (const auto placement : {grasp::Placement::Internal, grasp::Placement::RequireExternal}) {
        auto* incompatible = allocate(256, placement,
            placement == grasp::Placement::Internal ? grasp::Capability::Dma : grasp::Capability::None);
        const espos_lcd_dpi_buffer_t buffer{incompatible, 256};
        assert(espos_lcd_dpi_validate_buffers(&value, &buffer, 1) == ESP_ERR_INVALID_ARG);
        grasp::free(incompatible);
    }
    value.num_fbs = 2;
    std::array<espos_lcd_dpi_buffer_t, 2> overlapping{{{pointer, 128}, {static_cast<unsigned char*>(pointer) + 64, 128}}};
    assert(espos_lcd_dpi_validate_buffers(&value, overlapping.data(), overlapping.size()) == ESP_ERR_INVALID_ARG);
    overlapping[1] = {pointer, 128};
    assert(espos_lcd_dpi_validate_buffers(&value, overlapping.data(), overlapping.size()) == ESP_ERR_INVALID_ARG);
    auto* second = allocate(256);
    overlapping[1] = {second, 256};
    assert(espos_lcd_dpi_validate_buffers(&value, overlapping.data(), overlapping.size()) == ESP_OK);
    value.num_fbs = 3;
    auto* third = allocate(256);
    const std::array<espos_lcd_dpi_buffer_t, 3> three{{descriptor, {second, 256}, {third, 256}}};
    assert(espos_lcd_dpi_validate_buffers(&value, three.data(), three.size()) == ESP_OK);
    grasp::free(third); grasp::free(second); grasp::free(pointer);
    assert(fake::create_calls() == 0); // Validation performs no hardware operations.
    clean();
}

struct BeforeInit { unsigned calls = 0; esp_err_t result = ESP_OK; };
esp_err_t before_init(void* context)
{
    auto& state = *static_cast<BeforeInit*>(context);
    ++state.calls;
    assert(fake::sdk_references() == 1);
    fake::events.push_back({EventKind::BeforeInit, nullptr});
    return state.result;
}
void test_owner_success()
{
    fake::reset();
    fake::cache_alignment(256);
    DpiFramebuffer owner;
    BeforeInit callback;
    auto value = config(3, 4);
    assert(owner.start(fake::bus(), value, before_init, &callback) == ESP_OK);
    assert(owner.ready() && owner.data() && owner.handle() && callback.calls == 1);
    assert(fake::requests.size() == 1 && fake::requests[0].bytes == 256 && fake::requests[0].alignment == 256);
    assert(fake::requests[0].capabilities == (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
    assert(fake::internal_attempts() == 0 && count(EventKind::Reset) == 0 && count(EventKind::Init) == 1);
    const auto get = std::find_if(fake::events.begin(), fake::events.end(), [](auto event) { return event.kind == EventKind::Get; });
    const auto before = std::find_if(fake::events.begin(), fake::events.end(), [](auto event) { return event.kind == EventKind::BeforeInit; });
    const auto init = std::find_if(fake::events.begin(), fake::events.end(), [](auto event) { return event.kind == EventKind::Init; });
    assert(get < before && before < init);
    const auto pointer = owner.data(); const auto handle = owner.handle();
    const auto prior_events = fake::events.size();
    assert(owner.start(fake::bus(), value, before_init, &callback) == ESP_OK);
    assert(owner.data() == pointer && owner.handle() == handle && callback.calls == 1 && fake::events.size() == prior_events);
    assert(owner.release() == ESP_OK);
    assert(!owner.ready() && !owner.data() && !owner.handle());
    expect_delete_before_free(pointer);
    const auto released_events = fake::events.size();
    assert(owner.release() == ESP_OK && fake::events.size() == released_events);
    clean();
}
void test_owner_failures()
{
    for (unsigned variant = 0; variant < 6; ++variant) {
        fake::reset();
        auto value = config();
        if (variant == 1) value.num_fbs = 2;
        if (variant == 2) value.in_color_format = LCD_COLOR_FMT_RGB888;
        if (variant == 3) value.video_timing.h_size = 0;
        if (variant == 4) value.video_timing.v_size = 0;
        if (variant == 5) value = config(1, 1);
        DpiFramebuffer owner;
        assert(owner.start(variant == 0 ? nullptr : fake::bus(), value) == ESP_ERR_INVALID_ARG);
        assert(!owner.ready() && !owner.handle() && !owner.data());
        assert(fake::requests.empty() && fake::create_calls() == 0);
        clean();
    }
    for (unsigned stage = 0; stage < 5; ++stage) {
        fake::reset();
        DpiFramebuffer owner;
        BeforeInit callback;
        if (stage == 0) fake::fail(fake::Failure::Create, ESP_FAIL);
        if (stage == 1) fake::fail(fake::Failure::Get, ESP_FAIL);
        if (stage == 2) fake::mismatch_framebuffer(true);
        if (stage == 3) callback.result = ESP_FAIL;
        if (stage == 4) fake::fail(fake::Failure::Init, ESP_FAIL);
        assert(owner.start(fake::bus(), config(), before_init, &callback) == (stage == 2 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL));
        assert(!owner.ready() && !owner.data() && !owner.handle());
        assert(count(EventKind::Allocate) == 1 && count(EventKind::Free) == 1);
        assert(fake::delete_calls() == (stage == 0 ? 0u : 1u));
        assert(count(EventKind::Get) == (stage == 0 ? 0u : 1u));
        assert(callback.calls == (stage >= 3 ? 1u : 0u));
        assert(count(EventKind::Init) == (stage == 4 ? 1u : 0u) && count(EventKind::Reset) == 0);
        if (stage) expect_delete_before_free(fake::events.front().pointer);
        clean();
        fake::fail(fake::Failure::Create, ESP_OK); fake::fail(fake::Failure::Get, ESP_OK);
        fake::fail(fake::Failure::Init, ESP_OK); fake::mismatch_framebuffer(false); callback.result = ESP_OK;
        assert(owner.start(fake::bus(), config(), before_init, &callback) == ESP_OK);
        assert(owner.ready() && owner.release() == ESP_OK);
        clean();
    }
    for (unsigned stage = 0; stage < 4; ++stage) {
        fake::reset();
        if (stage == 0) fake::fail_external(true);
        if (stage == 1) fake::psram_available(false);
        if (stage == 2) fake::fail(fake::Failure::CacheAlignment, ESP_FAIL);
        if (stage == 3) fake::dma_accessible(false);
        DpiFramebuffer owner;
        const auto expected = stage <= 1 ? ESP_ERR_NO_MEM : stage == 2 ? ESP_FAIL : ESP_ERR_INVALID_ARG;
        assert(owner.start(fake::bus(), config()) == expected);
        assert(!owner.ready() && !owner.handle() && !owner.data());
        assert(fake::create_calls() == 0 && fake::internal_attempts() == 0);
        clean();
    }
}
void test_retained_failures_and_destruction()
{
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        fake::reset();
        DpiFramebuffer owner;
        if (scenario == 1) {
            fake::partial_create_failure(true); fake::fail(fake::Failure::Create, ESP_FAIL);
            fake::fail(fake::Failure::Delete, ESP_ERR_INVALID_STATE);
            assert(owner.start(fake::bus(), config()) == ESP_ERR_INVALID_STATE);
        } else if (scenario == 2) {
            BeforeInit callback; callback.result = ESP_FAIL;
            fake::fail(fake::Failure::Delete, ESP_ERR_INVALID_STATE);
            assert(owner.start(fake::bus(), config(), before_init, &callback) == ESP_ERR_INVALID_STATE);
            assert(callback.calls == 1 && count(EventKind::Init) == 0);
        } else {
            assert(owner.start(fake::bus(), config()) == ESP_OK);
            fake::fail(fake::Failure::Delete, ESP_ERR_INVALID_STATE);
            assert(owner.release() == ESP_ERR_INVALID_STATE);
        }
        const auto pointer = owner.data(); const auto handle = owner.handle();
        assert(pointer && handle && !owner.ready());
        assert(fake::sdk_references() == 1 && fake::live_allocations() == 1 && count(EventKind::Free) == 0);
        const auto prior_events = fake::events.size();
        assert(owner.start(fake::bus(), config()) == ESP_ERR_INVALID_STATE);
        assert(fake::events.size() == prior_events && owner.data() == pointer && owner.handle() == handle);
        fake::fail(fake::Failure::Delete, ESP_OK);
        assert(owner.release() == ESP_OK);
        clean();
    }
    fake::reset();
    {
        DpiFramebuffer first, second;
        assert(first.start(fake::bus(), config()) == ESP_OK && second.start(fake::bus(), config()) == ESP_OK);
        assert(first.data() != second.data() && fake::sdk_references() == 2);
    }
    assert(fake::delete_calls() == 2 && count(EventKind::Free) == 2);
    clean();
    fake::reset();
    void* retained = nullptr; esp_lcd_panel_handle_t handle = nullptr;
    {
        DpiFramebuffer owner;
        assert(owner.start(fake::bus(), config()) == ESP_OK);
        retained = owner.data(); handle = owner.handle();
        fake::fail(fake::Failure::Delete, ESP_FAIL);
    }
    assert(count(EventKind::Free) == 0 && fake::sdk_references() == 1 && !fake::freed_while_referenced);
    fake::fail(fake::Failure::Delete, ESP_OK);
    assert(esp_lcd_panel_del(handle) == ESP_OK); grasp::free(retained);
    clean();
}

int main(int argc, char** argv)
{
    const std::string suite = argc == 2 ? argv[1] : "all";
    if (suite == "all" || suite == "requirements") test_requirements();
    if (suite == "all" || suite == "validation") test_validation();
    if (suite == "all" || suite == "ownership") {
        test_owner_success(); test_owner_failures(); test_retained_failures_and_destruction();
    }
    assert(suite == "all" || suite == "requirements" || suite == "validation" || suite == "ownership");
    std::cout << "P4 production DPI " << suite << " contracts passed.\n";
}

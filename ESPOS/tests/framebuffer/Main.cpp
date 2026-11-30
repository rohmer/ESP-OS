#include "espos_keyboard/detail/RgbFramebuffer.h"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <limits>
#include <type_traits>

using espos::keyboard::detail::RgbFramebuffer;
using fake_framebuffer::EventKind;
namespace fake = fake_framebuffer;
constexpr std::size_t framebuffer_bytes = 800 * 480 * 2;

static_assert(!std::is_copy_constructible_v<RgbFramebuffer>);
static_assert(!std::is_move_constructible_v<RgbFramebuffer>);
constexpr auto request = espos::keyboard::detail::rgb_framebuffer_request(framebuffer_bytes);
static_assert(request.sizeBytes == framebuffer_bytes && request.alignment == 64);
static_assert(request.placement == grasp::Placement::RequireExternal);
static_assert(request.capabilities == grasp::Capability::Dma);

esp_lcd_rgb_panel_config_t config()
{
    esp_lcd_rgb_panel_config_t value{};
    value.in_color_format = LCD_COLOR_FMT_RGB565;
    value.timings.h_res = 800; value.timings.v_res = 480;
    value.bounce_buffer_size_px = 800 * 10;
    value.dma_burst_size = 64;
    return value;
}
std::size_t count(EventKind kind)
{
    return std::count_if(fake::events.begin(), fake::events.end(), [=](const auto& event) { return event.kind == kind; });
}
void check_clean()
{
    assert(fake_heap_caps_allocations.empty());
    assert(fake::sdk_references.empty());
    assert(!fake::freed_while_referenced && !fake::freed_unknown_pointer);
}
void check_deletion_before_free(const void* pointer)
{
    const auto deletion = std::find_if(fake::events.begin(), fake::events.end(), [=](const auto& event) {
        return event.kind == EventKind::Delete && event.pointer == pointer;
    });
    const auto freed = std::find_if(fake::events.begin(), fake::events.end(), [=](const auto& event) {
        return event.kind == EventKind::Free && event.pointer == pointer;
    });
    assert(deletion != fake::events.end() && freed != fake::events.end() && deletion < freed);
}

void test_success_and_idempotence()
{
    fake::reset();
    RgbFramebuffer owner;
    const auto original = config();
    assert(owner.start(original, framebuffer_bytes) == ESP_OK);
    assert(owner.ready() && owner.data() && owner.handle());
    assert(original.num_fbs == 0 && !original.flags.fb_in_psram && !original.user_fbs[0]);
    assert(fake::requests.size() == 1 && fake::requests[0].bytes == framebuffer_bytes);
    assert(fake::requests[0].alignment == 64);
    const auto required = MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    assert(fake::requests[0].capabilities == required);
    assert(fake_heap_caps_internal_attempts == 0);
    const auto pointer = owner.data();
    const auto handle = owner.handle();
    const auto event_count = fake::events.size();
    assert(owner.start(original, framebuffer_bytes) == ESP_OK);
    assert(owner.data() == pointer && owner.handle() == handle && fake::events.size() == event_count);
    assert(owner.release() == ESP_OK);
    assert(!owner.ready() && !owner.data() && !owner.handle());
    assert(count(EventKind::Allocate) == 1 && count(EventKind::Free) == 1 && fake::delete_calls == 1);
    check_deletion_before_free(pointer);
    check_clean();
    const auto released_events = fake::events.size();
    assert(owner.release() == ESP_OK && fake::events.size() == released_events);
}

void test_initialization_failures()
{
    for (unsigned stage = 0; stage < 5; ++stage) {
        fake::reset();
        RgbFramebuffer owner;
        if (stage == 0) fake::create_result = ESP_FAIL;
        if (stage == 1) fake::get_result = ESP_FAIL;
        if (stage == 2) fake::reset_result = ESP_FAIL;
        if (stage == 3) fake::init_result = ESP_FAIL;
        if (stage == 4) fake::mismatch_framebuffer = true;
        assert(owner.start(config(), framebuffer_bytes) == (stage == 4 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL));
        assert(!owner.ready() && !owner.data() && !owner.handle());
        assert(count(EventKind::Allocate) == 1 && count(EventKind::Free) == 1);
        assert(fake::delete_calls == (stage == 0 ? 0u : 1u));
        assert(count(EventKind::Get) == (stage == 0 ? 0u : 1u));
        assert(count(EventKind::Reset) == (stage == 2 || stage == 3 ? 1u : 0u));
        assert(count(EventKind::Init) == (stage == 3 ? 1u : 0u));
        if (stage != 0) check_deletion_before_free(fake::events.front().pointer);
        check_clean();
        // A failed start with successful cleanup remains retryable.
        fake::create_result = fake::get_result = fake::reset_result = fake::init_result = ESP_OK;
        fake::mismatch_framebuffer = false;
        assert(owner.start(config(), framebuffer_bytes) == ESP_OK);
        assert(owner.ready() && owner.release() == ESP_OK);
        assert(count(EventKind::Free) == 2);
        check_clean();
    }
}

void test_missing_and_exhausted_psram()
{
    for (const bool missing : {false, true}) {
        fake::reset();
        if (missing) fake_heap_caps_external_total = 0;
        else fake_heap_caps_fail_external = true;
        RgbFramebuffer owner;
        assert(owner.start(config(), framebuffer_bytes) == ESP_ERR_NO_MEM);
        assert(!owner.ready() && !owner.data() && !owner.handle());
        assert(fake::create_calls == 0 && fake_heap_caps_internal_attempts == 0);
        assert(count(EventKind::Allocate) == 0 && count(EventKind::Free) == 0);
        check_clean();
    }
}

void test_invalid_requests_do_not_allocate()
{
    for (unsigned variant = 0; variant < 12; ++variant) {
        fake::reset();
        auto value = config();
        if (variant == 1) value.num_fbs = 2;
        if (variant == 2) value.flags.double_fb = true;
        if (variant == 3) value.flags.no_fb = true;
        unsigned char caller_storage = 0;
        if (variant >= 4 && variant <= 6) value.user_fbs[variant - 4] = &caller_storage;
        if (variant == 7) value.timings.h_res = 0;
        if (variant == 8) value.timings.v_res = 0;
        if (variant == 9) value.in_color_format = LCD_COLOR_FMT_RGB888;
        if (variant == 11) value.timings.h_res = value.timings.v_res = std::numeric_limits<std::uint32_t>::max();
        RgbFramebuffer owner;
        const auto bytes = variant == 0 ? 0 : variant == 10 ? framebuffer_bytes - 1 : framebuffer_bytes;
        assert(owner.start(value, bytes) == ESP_ERR_INVALID_ARG);
        assert(!owner.ready() && !owner.data() && !owner.handle());
        assert(fake::requests.empty() && fake::create_calls == 0);
        check_clean();
    }
}

void test_delete_failure_retains_borrowed_storage()
{
    fake::reset();
    RgbFramebuffer owner;
    assert(owner.start(config(), framebuffer_bytes) == ESP_OK);
    const auto pointer = owner.data();
    const auto handle = owner.handle();
    fake::delete_result = ESP_FAIL;
    assert(owner.release() == ESP_FAIL);
    assert(!owner.ready() && owner.data() == pointer && owner.handle() == handle);
    assert(fake::sdk_references.count(pointer) == 1 && fake_heap_caps_allocations.count(pointer) == 1);
    assert(count(EventKind::Free) == 0);
    const auto event_count = fake::events.size();
    assert(owner.start(config(), framebuffer_bytes) == ESP_ERR_INVALID_STATE);
    assert(fake::events.size() == event_count && !owner.ready());
    fake::delete_result = ESP_OK;
    assert(owner.release() == ESP_OK);
    assert(fake::delete_calls == 2 && count(EventKind::Free) == 1);
    check_clean();
}

void test_failed_start_with_failed_cleanup()
{
    fake::reset();
    RgbFramebuffer owner;
    fake::init_result = ESP_FAIL;
    fake::delete_result = ESP_ERR_INVALID_STATE;
    assert(owner.start(config(), framebuffer_bytes) == ESP_ERR_INVALID_STATE);
    assert(!owner.ready() && owner.data() && owner.handle());
    assert(count(EventKind::Free) == 0 && fake::sdk_references.size() == 1);
    fake::init_result = ESP_OK;
    assert(owner.start(config(), framebuffer_bytes) == ESP_ERR_INVALID_STATE);
    assert(fake::create_calls == 1 && !owner.ready());
    fake::delete_result = ESP_OK;
    assert(owner.release() == ESP_OK);
    check_clean();
    assert(owner.start(config(), framebuffer_bytes) == ESP_OK && owner.ready());
    assert(owner.release() == ESP_OK);
    check_clean();
}

void test_destructor_and_multiple_owners()
{
    fake::reset();
    {
        RgbFramebuffer first, second;
        assert(first.start(config(), framebuffer_bytes) == ESP_OK);
        assert(second.start(config(), framebuffer_bytes) == ESP_OK);
        assert(first.data() != second.data() && first.handle() != second.handle());
        assert(fake::sdk_references.size() == 2);
    }
    assert(fake::delete_calls == 2 && count(EventKind::Free) == 2);
    check_clean();
    fake::reset();
    void* retained = nullptr;
    esp_lcd_panel_handle_t retained_handle = nullptr;
    {
        RgbFramebuffer owner;
        assert(owner.start(config(), framebuffer_bytes) == ESP_OK);
        retained = owner.data(); retained_handle = owner.handle();
        fake::delete_result = ESP_FAIL;
    }
    // Permanent SDK teardown failure must leak safely rather than free live DMA storage.
    assert(count(EventKind::Free) == 0 && fake::sdk_references.count(retained) == 1);
    assert(!fake::freed_while_referenced);
    // Dispose the intentionally retained test fixture after restoring the fake SDK.
    fake::delete_result = ESP_OK;
    assert(esp_lcd_panel_del(retained_handle) == ESP_OK);
    grasp::free(retained);
    check_clean();
}

int main()
{
    test_success_and_idempotence();
    test_initialization_failures();
    test_missing_and_exhausted_psram();
    test_invalid_requests_do_not_allocate();
    test_delete_failure_retains_borrowed_storage();
    test_failed_start_with_failed_cleanup();
    test_destructor_and_multiple_owners();
    std::cout << "RGB framebuffer ownership, DMA placement, initialization failures and teardown contracts passed.\n";
}

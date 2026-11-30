#include "FakeControl.h"
#include "espos_lcd_dpi.h"
#include "esp_heap_caps.h"
#include "esp_cache.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstring>
#include <unordered_set>

// Share Grasp's checked allocation instrumentation, adding P4 external DMA
// support locally so tests for targets without external DMA remain unchanged.
#define heap_caps_malloc p4_base_malloc
#define heap_caps_calloc p4_base_calloc
#define heap_caps_realloc p4_base_realloc
#define heap_caps_aligned_alloc p4_base_aligned_alloc
#define heap_caps_free p4_base_free
#define heap_caps_get_allocated_size p4_base_allocated_size
#define heap_caps_get_total_size p4_base_total
#define heap_caps_get_free_size p4_base_free_size
#define heap_caps_get_minimum_free_size p4_base_minimum
#define heap_caps_get_largest_free_block p4_base_largest
#include "../../components/grasp/tests/native/fakes/esp_heap_caps.h"
#undef heap_caps_malloc
#undef heap_caps_calloc
#undef heap_caps_realloc
#undef heap_caps_aligned_alloc
#undef heap_caps_free
#undef heap_caps_get_allocated_size
#undef heap_caps_get_total_size
#undef heap_caps_get_free_size
#undef heap_caps_get_minimum_free_size
#undef heap_caps_get_largest_free_block

struct esp_lcd_panel_t { void* framebuffer = nullptr; bool active = false; };
struct esp_lcd_dsi_bus_t { unsigned unused = 0; };

namespace p4_fake {
std::vector<Event> events;
std::vector<Request> requests;
bool freed_while_referenced = false;
bool freed_unknown_pointer = false;
namespace {
struct Region { const void* pointer; std::size_t bytes; std::uint32_t caps; };
std::vector<Region> regions;
std::unordered_set<const void*> references;
std::array<esp_lcd_panel_t, 4> panels;
esp_lcd_dsi_bus_t test_bus;
esp_err_t create_result, get_result, init_result, delete_result, alignment_result;
bool mismatch, retain_failed_create, dma_access = true;
std::size_t cache_align = 64, dma_align = 64, line_align = 64;
unsigned creates = 0, deletes = 0;
}
void reset()
{
    assert(fake_heap_caps_allocations.empty() && references.empty());
    fake_heap_caps_reset();
    fake_heap_caps_external_total = 16 * 1024 * 1024;
    fake_heap_caps_external_free = fake_heap_caps_external_total;
    events.clear(); requests.clear(); regions.clear();
    freed_while_referenced = freed_unknown_pointer = false;
    create_result = get_result = init_result = delete_result = alignment_result = ESP_OK;
    mismatch = retain_failed_create = false;
    dma_access = true;
    cache_align = dma_align = line_align = 64;
    creates = deletes = 0;
    for (auto& panel : panels) { assert(!panel.active); panel = {}; }
}
void fail(Failure operation, esp_err_t result)
{
    switch (operation) {
        case Failure::Create: create_result = result; break;
        case Failure::Get: get_result = result; break;
        case Failure::Init: init_result = result; break;
        case Failure::Delete: delete_result = result; break;
        case Failure::CacheAlignment: alignment_result = result; break;
    }
}
void fail_external(bool enabled) { fake_heap_caps_fail_external = enabled; }
void psram_available(bool enabled) { fake_heap_caps_external_total = enabled ? 16 * 1024 * 1024 : 0; }
void mismatch_framebuffer(bool enabled) { mismatch = enabled; }
void partial_create_failure(bool enabled) { retain_failed_create = enabled; }
void cache_alignment(std::size_t alignment) { cache_align = alignment; }
void dma_alignment(std::size_t alignment) { dma_align = alignment; }
void dma_accessible(bool enabled) { dma_access = enabled; }
void line_alignment(std::size_t alignment) { line_align = alignment; }
void mark_region(const void* pointer, std::size_t bytes, std::uint32_t caps) { regions.push_back({pointer, bytes, caps}); }
std::size_t live_allocations() { return fake_heap_caps_allocations.size(); }
std::size_t sdk_references() { return references.size(); }
std::size_t internal_attempts() { return fake_heap_caps_internal_attempts; }
unsigned create_calls() { return creates; }
unsigned delete_calls() { return deletes; }
esp_lcd_dsi_bus_handle_t bus() { return &test_bus; }

std::uint32_t pointer_caps(const void* pointer)
{
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    for (const auto& [base, caps] : fake_heap_caps_allocations) {
        const auto begin = reinterpret_cast<std::uintptr_t>(base);
        if (address >= begin && address - begin < fake_heap_caps_sizes.at(base)) return caps;
    }
    for (const auto& region : regions) {
        const auto begin = reinterpret_cast<std::uintptr_t>(region.pointer);
        if (address >= begin && address - begin < region.bytes) return region.caps;
    }
    return 0;
}
std::uint32_t base_caps(std::uint32_t caps)
{ return (caps & MALLOC_CAP_SPIRAM) ? caps & ~MALLOC_CAP_DMA : caps; }
void* record(void* pointer, std::size_t bytes, std::uint32_t caps, bool clear)
{
    if (pointer) {
        fake_heap_caps_allocations[pointer] = caps;
        std::memset(pointer, clear ? 0 : 0xa5, bytes);
        events.push_back({EventKind::Allocate, pointer});
    }
    return pointer;
}
}

extern "C" {
const char* esp_err_to_name(esp_err_t) { return "injected SDK failure"; }
void* heap_caps_malloc(size_t bytes, uint32_t caps)
{
    p4_fake::requests.push_back({bytes, alignof(std::max_align_t), caps});
    return p4_fake::record(p4_base_malloc(bytes, p4_fake::base_caps(caps)), bytes, caps, false);
}
void* heap_caps_calloc(size_t count, size_t bytes, uint32_t caps)
{
    p4_fake::requests.push_back({count * bytes, alignof(std::max_align_t), caps});
    return p4_fake::record(p4_base_calloc(count, bytes, p4_fake::base_caps(caps)), count * bytes, caps, true);
}
void* heap_caps_aligned_alloc(size_t alignment, size_t bytes, uint32_t caps)
{
    p4_fake::requests.push_back({bytes, alignment, caps});
    return p4_fake::record(p4_base_aligned_alloc(alignment, bytes, p4_fake::base_caps(caps)), bytes, caps, false);
}
void* heap_caps_realloc(void* pointer, size_t bytes, uint32_t caps)
{
    auto* resized = p4_base_realloc(pointer, bytes, p4_fake::base_caps(caps));
    if (resized) fake_heap_caps_allocations[resized] = caps;
    return resized;
}
void heap_caps_free(void* pointer)
{
    if (!pointer) return;
    p4_fake::freed_while_referenced |= p4_fake::references.count(pointer) != 0;
    p4_fake::freed_unknown_pointer |= fake_heap_caps_allocations.count(pointer) == 0;
    p4_fake::events.push_back({p4_fake::EventKind::Free, pointer});
    p4_base_free(pointer);
}
size_t heap_caps_get_allocated_size(const void* pointer) { return p4_base_allocated_size(pointer); }
size_t heap_caps_get_total_size(uint32_t caps) { return p4_base_total(p4_fake::base_caps(caps)); }
size_t heap_caps_get_free_size(uint32_t caps) { return p4_base_free_size(p4_fake::base_caps(caps)); }
size_t heap_caps_get_minimum_free_size(uint32_t caps) { return p4_base_minimum(p4_fake::base_caps(caps)); }
size_t heap_caps_get_largest_free_block(uint32_t caps) { return p4_base_largest(p4_fake::base_caps(caps)); }
bool esp_ptr_external_ram(const void* pointer) { return (p4_fake::pointer_caps(pointer) & MALLOC_CAP_SPIRAM) != 0; }
bool esp_ptr_internal(const void* pointer) { return (p4_fake::pointer_caps(pointer) & MALLOC_CAP_INTERNAL) != 0; }
bool esp_ptr_dma_capable(const void* pointer)
{ return (p4_fake::pointer_caps(pointer) & (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)) == (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA); }
bool esp_ptr_dma_ext_capable(const void* pointer)
{ return p4_fake::dma_access && (p4_fake::pointer_caps(pointer) & (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)) == (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA); }
size_t esp_cache_get_line_size_by_addr(const void*) { return p4_fake::line_align; }
esp_err_t esp_cache_get_alignment(uint32_t caps, size_t* alignment)
{
    assert(alignment && (caps & (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)) == (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA));
    if (p4_fake::alignment_result == ESP_OK) *alignment = p4_fake::cache_align;
    return p4_fake::alignment_result;
}
size_t dma2d_get_alloc_alignment(void) { return p4_fake::dma_align; }
size_t color_hal_pixel_format_fourcc_get_bit_depth(lcd_color_format_t format)
{
    switch (format) {
        case LCD_COLOR_FMT_RGB565: return 16;
        case LCD_COLOR_FMT_RGB888: return 24;
        case LCD_COLOR_FMT_L8: return 8;
        case LCD_COLOR_FMT_RGB444: return 12;
        case LCD_COLOR_FMT_YUV422_YUYV:
        case LCD_COLOR_FMT_YUV422_YVYU:
        case LCD_COLOR_FMT_YUV422_VYUY:
        case LCD_COLOR_FMT_YUV422_UYVY: return 16;
        default: assert(false && "Production must reject unknown formats before the SDK HAL asserts"); return 0;
    }
}
esp_err_t esp_cache_msync(void*, size_t, int) { return ESP_OK; }

esp_err_t espos_lcd_new_panel_dpi_with_buffers(esp_lcd_dsi_bus_handle_t bus,
    const esp_lcd_dpi_panel_config_t* config, const espos_lcd_dpi_buffer_t* buffers,
    size_t count, esp_lcd_panel_handle_t* result)
{
    assert(bus && result && count == 1);
    ++p4_fake::creates;
    p4_fake::events.push_back({p4_fake::EventKind::Create, buffers[0].data});
    const auto valid = espos_lcd_dpi_validate_buffers(config, buffers, count);
    assert(valid == ESP_OK); // Executes the production C validation module.
    const auto* begin = static_cast<const unsigned char*>(buffers[0].data);
    assert(std::all_of(begin, begin + buffers[0].size_bytes, [](auto byte) { return byte == 0; }));
    if (p4_fake::create_result != ESP_OK && !p4_fake::retain_failed_create) return p4_fake::create_result;
    for (auto& panel : p4_fake::panels) {
        if (panel.active) continue;
        panel = {buffers[0].data, true};
        p4_fake::references.insert(panel.framebuffer);
        *result = &panel;
        return p4_fake::create_result;
    }
    return ESP_ERR_NO_MEM;
}
esp_err_t espos_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t panel, uint32_t count, void** output, ...)
{
    assert(panel && panel->active && count == 1 && output);
    p4_fake::events.push_back({p4_fake::EventKind::Get, panel->framebuffer});
    if (p4_fake::get_result != ESP_OK) return p4_fake::get_result;
    *output = p4_fake::mismatch ? nullptr : panel->framebuffer;
    return ESP_OK;
}
esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    p4_fake::events.push_back({p4_fake::EventKind::Reset, panel->framebuffer});
    return ESP_ERR_NOT_SUPPORTED; // DPI's base.reset is NULL; board setup owns reset.
}
esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    p4_fake::events.push_back({p4_fake::EventKind::Init, panel->framebuffer});
    return p4_fake::init_result;
}
esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    ++p4_fake::deletes;
    p4_fake::events.push_back({p4_fake::EventKind::Delete, panel->framebuffer});
    if (p4_fake::delete_result != ESP_OK) return p4_fake::delete_result;
    p4_fake::references.erase(panel->framebuffer);
    panel->active = false;
    return ESP_OK;
}
}

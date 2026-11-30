#pragma once

#include "esp_lcd_panel_ops.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace p4_fake {
enum class EventKind { Allocate, Create, Get, BeforeInit, Reset, Init, Delete, Free };
enum class Failure { Create, Get, Init, Delete, CacheAlignment };
struct Event { EventKind kind; const void* pointer; };
struct Request { std::size_t bytes, alignment; std::uint32_t capabilities; };
extern std::vector<Event> events;
extern std::vector<Request> requests;
extern bool freed_while_referenced;
extern bool freed_unknown_pointer;
void reset();
void fail(Failure operation, esp_err_t result);
void fail_external(bool enabled);
void psram_available(bool enabled);
void mismatch_framebuffer(bool enabled);
void partial_create_failure(bool enabled);
void cache_alignment(std::size_t alignment);
void dma_alignment(std::size_t alignment);
void dma_accessible(bool enabled);
void line_alignment(std::size_t alignment);
void mark_region(const void* pointer, std::size_t bytes, std::uint32_t capabilities);
std::size_t live_allocations();
std::size_t sdk_references();
std::size_t internal_attempts();
unsigned create_calls();
unsigned delete_calls();
esp_lcd_dsi_bus_handle_t bus();
}

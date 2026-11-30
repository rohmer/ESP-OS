#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace fake_framebuffer {
enum class EventKind { Allocate, Create, Get, Reset, Init, Delete, Free };
struct Event { EventKind kind; const void* pointer; };
struct Request { std::size_t bytes; std::size_t alignment; std::uint32_t capabilities; };
inline std::vector<Event> events;
inline std::vector<Request> requests;
inline std::unordered_set<const void*> sdk_references;
inline bool freed_while_referenced = false;
inline bool freed_unknown_pointer = false;
}

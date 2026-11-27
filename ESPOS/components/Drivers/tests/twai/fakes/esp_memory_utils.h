#pragma once
namespace fake { extern bool internal; }
inline bool esp_ptr_internal(const void*) { return fake::internal; }

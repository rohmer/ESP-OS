#pragma once
#include <cstddef>
namespace fault {
enum class Mode { None, Random, Pbkdf2, HmacCreate, HmacDigest };
inline Mode mode=Mode::None;
inline std::size_t liveContexts=0;
inline std::size_t digestCalls=0;
inline void reset() { mode=Mode::None; digestCalls=0; }
}

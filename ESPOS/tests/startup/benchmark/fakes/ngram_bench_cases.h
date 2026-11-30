#pragma once
#include <cstddef>
namespace keyboard_parity {
struct PrefixCase { const char *name, *prefix, *previous, *older, *words[3]; std::size_t count; };
struct AutocorrectCase { const char *name, *typed, *previous, *older, *word; double probability; };
inline constexpr char kModelSha256[] = "0000000000000000000000000000000000000000000000000000000000000000";
inline constexpr PrefixCase kPrefixCases[] = {{"prefix", "t", "", "", {"the", nullptr, nullptr}, 1}};
inline constexpr AutocorrectCase kAutocorrectCases[] = {{"correction", "teh", "", "", "the", 0.9}};
}

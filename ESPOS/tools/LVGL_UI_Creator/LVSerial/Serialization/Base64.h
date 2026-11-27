#pragma once

//
//  base64 encoding and decoding with C++.
//  Version: 1.01.00
//

#include <string>
#include <string_view>

std::string base64_encode(unsigned char const*, unsigned int len);
std::string base64_decode_view(std::string_view s);
// Preserve the original desktop/helper API, including JSON's existing string
// conversion. A separate view name avoids ambiguous JSON conversion operators.
std::string base64_decode(std::string const& s);
template<class Allocator>
std::string base64_decode(std::basic_string<char, std::char_traits<char>, Allocator> const& s)
{
    return base64_decode_view(std::string_view(s.data(), s.size()));
}

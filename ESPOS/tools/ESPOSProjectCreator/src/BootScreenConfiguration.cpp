#include "BootScreenConfiguration.h"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <vector>

namespace espos::creator {
namespace detail {
bool valid_boot_color(const std::string& value) {
    if (value.size() != 7 || value.front() != '#') return false;
    for (std::size_t i = 1; i < value.size(); ++i)
        if (!((value[i] >= '0' && value[i] <= '9') || (value[i] >= 'a' && value[i] <= 'f') ||
              (value[i] >= 'A' && value[i] <= 'F'))) return false;
    return true;
}
bool valid_boot_title(const std::string& value) {
    if (value.empty() || value.size() > 96) return false;
    bool visible = false;
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<unsigned char>(value[i++]);
        std::uint32_t cp = first; unsigned continuation = 0;
        if (first >= 0xc2 && first <= 0xdf) { cp = first & 31; continuation = 1; }
        else if (first >= 0xe0 && first <= 0xef) { cp = first & 15; continuation = 2; }
        else if (first >= 0xf0 && first <= 0xf4) { cp = first & 7; continuation = 3; }
        else if (first >= 0x80) return false;
        if (i + continuation > value.size()) return false;
        for (unsigned n = 0; n < continuation; ++n) {
            const auto c = static_cast<unsigned char>(value[i++]);
            if ((c & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (c & 63);
        }
        if ((continuation == 1 && cp < 0x80) || (continuation == 2 && cp < 0x800) ||
            (continuation == 3 && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ||
            cp < 0x20 || (cp >= 0x7f && cp <= 0x9f)) return false;
        if (cp != 0x20) visible = true;
    }
    return visible;
}
namespace {
std::string quote(const std::string& value) {
    std::ostringstream result; result << std::quoted(value); return result.str();
}
}
std::string boot_yaml(const Options& options) {
    std::string result = "\nboot_screen:\n  title: " + quote(options.boot_title) +
        "\n  logo: " + quote(options.boot_logo.empty() ? "" : boot_logo_asset) + "\n  colors:\n";
    for (const auto& field : boot_colors) result += std::string("    ") + field.yaml + ": " + quote(options.*field.member) + "\n";
    return result;
}
std::string boot_metadata(const Options& options) {
    std::string result = ",\n  \"boot_screen_version\": 1,\n  \"boot_title\": " + quote(options.boot_title) +
        ",\n  \"boot_logo\": " + quote(options.boot_logo.empty() ? "" : boot_logo_asset);
    for (const auto& field : boot_colors) result += ",\n  " + quote(field.key) + ": " + quote(options.*field.member);
    return result;
}
} // namespace detail

std::string validate_boot_configuration(const Options& options) {
    if (!detail::valid_boot_title(options.boot_title)) return "Boot title must contain 1-96 UTF-8 bytes of text without control characters.";
    for (const auto& field : detail::boot_colors)
        if (!detail::valid_boot_color(options.*field.member)) return std::string("Boot color ") + field.yaml + " must use #RRGGBB.";
    if (options.boot_logo.empty()) return {};
    try {
        if (!fs::is_regular_file(options.boot_logo)) return "Select an existing PNG file for the boot logo, or remove the logo selection.";
        const auto size = fs::file_size(options.boot_logo);
        if (size > 2u * 1024u * 1024u) return "Boot logo PNG must be no larger than 2 MiB.";
        std::ifstream input(options.boot_logo, std::ios::binary);
        const std::vector<unsigned char> data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        const unsigned char signature[]{137,80,78,71,13,10,26,10};
        if (data.size() < 57 || !std::equal(std::begin(signature), std::end(signature), data.begin())) return "Boot logo must be a complete PNG image.";
        const auto u32 = [&](std::size_t n) { return (std::uint32_t(data[n]) << 24) | (std::uint32_t(data[n+1]) << 16) | (std::uint32_t(data[n+2]) << 8) | data[n+3]; };
        bool header = false, pixels = false, palette = false, ended = false; unsigned type = 0;
        for (std::size_t pos = 8; pos < data.size();) {
            if (data.size() - pos < 12) return "Boot logo PNG has a truncated chunk.";
            const auto count = u32(pos);
            if (count > data.size() - pos - 12) return "Boot logo PNG has a truncated chunk.";
            std::uint32_t crc = 0xffffffffu;
            for (std::size_t i = pos + 4; i < pos + 8 + count; ++i) {
                crc ^= data[i];
                for (unsigned b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            if ((crc ^ 0xffffffffu) != u32(pos + 8 + count)) return "Boot logo PNG has an invalid chunk checksum.";
            const std::string kind(reinterpret_cast<const char*>(data.data() + pos + 4), 4);
            if (!header && kind != "IHDR") return "Boot logo PNG must begin with IHDR.";
            if (kind == "IHDR") {
                if (header || count != 13) return "Boot logo PNG has an invalid IHDR.";
                header = true; const auto width = u32(pos+8), height = u32(pos+12); type = data[pos+17];
                if (!width || !height || width > 512 || height > 512 || std::uint64_t(width) * height > 65536)
                    return "Boot logo must be at most 512 by 512 pixels and 65,536 pixels in total.";
                if (data[pos+16] != 8 || (type != 0 && type != 2 && type != 3 && type != 4 && type != 6) ||
                    data[pos+18] || data[pos+19] || data[pos+20]) return "Boot logo requires a non-interlaced, 8-bit PNG image.";
            } else if (kind == "PLTE") { if (!count || count % 3 || count > 768 || pixels) return "Invalid boot logo PNG palette."; palette = true; }
            else if (kind == "IDAT") { if (type == 3 && !palette) return "Boot logo PNG palette is missing."; pixels = pixels || count != 0; }
            else if (kind == "IEND") { if (count || !pixels || pos + 12 != data.size()) return "Boot logo PNG has an invalid ending."; ended = true; }
            else if ((data[pos+4] & 32u) == 0) return "Boot logo PNG contains an unsupported critical chunk.";
            pos += 12 + count;
        }
        if (!ended) return "Boot logo PNG is incomplete.";
        return {};
    } catch (const std::exception& error) { return std::string("Cannot read boot logo: ") + error.what(); }
}
} // namespace espos::creator

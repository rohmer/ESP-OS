#include "Settings.h"
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace espos::creator {
namespace {
std::filesystem::path environment_path(const char* name) {
#ifdef _WIN32
    const auto wide_name = std::filesystem::path(name).wstring();
    const auto size = GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    GetEnvironmentVariableW(wide_name.c_str(), value.data(), size);
    value.resize(size - 1);
    return std::filesystem::path(value);
#else
    const auto value = std::getenv(name);
    return value ? std::filesystem::u8path(value) : std::filesystem::path{};
#endif
}
}

std::filesystem::path default_settings_path() {
    if (auto custom = environment_path("ESPOS_PROJECT_CREATOR_SETTINGS"); !custom.empty()) return custom;
#ifdef _WIN32
    auto parent = environment_path("APPDATA");
#elif defined(__APPLE__)
    auto parent = environment_path("HOME") / "Library/Application Support";
#else
    auto parent = environment_path("XDG_CONFIG_HOME");
    if (parent.empty()) parent = environment_path("HOME") / ".config";
#endif
    if (parent.empty()) parent = std::filesystem::current_path();
    return parent / "ESPOSProjectCreator/settings.conf";
}

unsigned load_qemu_trace_port_setting(const std::filesystem::path& path) {
    unsigned result = default_qemu_trace_port;
    std::ifstream input(path, std::ios::binary);
    std::string header, key, value;
    if (!std::getline(input, header) || header != "ESPOS_PROJECT_CREATOR_SETTINGS 1") return result;
    while (input >> key >> std::quoted(value)) {
        if (key != "qemu_trace_port") continue;
        unsigned port = 0;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);
        if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && port && port <= 65535)
            result = port;
    }
    return result;
}
}

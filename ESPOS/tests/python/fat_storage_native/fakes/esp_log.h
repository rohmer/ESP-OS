#pragma once
#include <cstdarg>
#include <cstdio>
struct FakeLogs {
    int successes = 0, errors = 0;
    char last[512]{};
};
inline FakeLogs fakeLogs;
inline void fake_log(bool error, const char* format, ...) {
    error ? ++fakeLogs.errors : ++fakeLogs.successes;
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(fakeLogs.last, sizeof(fakeLogs.last), format, arguments);
    va_end(arguments);
}
#define ESP_LOGI(tag, ...) fake_log(false, __VA_ARGS__)
#define ESP_LOGE(tag, ...) fake_log(true, __VA_ARGS__)

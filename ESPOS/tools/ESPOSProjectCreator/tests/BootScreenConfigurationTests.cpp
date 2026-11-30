#include "BootScreenConfiguration.h"
#include "BootScreenTestPng.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace espos::creator;
namespace {
void check(bool value, const char* text) { if (!value) throw std::runtime_error(text); }
void run() {
    Options options;
    check(validate_boot_configuration(options).empty(), "Default branding rejected");
    for (const auto* title : {"", "  ", "line\nbreak", "\x7f", "\xc0\x80", "\xed\xa0\x80"}) {
        options.boot_title = title;
        check(!validate_boot_configuration(options).empty(), "Invalid boot title accepted");
    }
    options.boot_title = std::string(96, 'x');
    check(validate_boot_configuration(options).empty(), "96-byte title rejected");
    options.boot_title += 'x'; check(!validate_boot_configuration(options).empty(), "Overlong title accepted");
    options.boot_title = "Caf\xc3\xa9 \"Console\"";
    for (const auto& color : detail::boot_colors) {
        const auto original = options.*color.member;
        for (const auto* invalid : {"#fff", "123456", "#gg0000", "#1234567"}) {
            options.*color.member = invalid; check(!validate_boot_configuration(options).empty(), "Invalid boot color accepted");
        }
        options.*color.member = "#Ab12Ef"; check(validate_boot_configuration(options).empty(), "Uppercase color rejected");
        options.*color.member = original;
    }
    const auto path = fs::temp_directory_path() / ("boot-logo-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".png");
    struct Cleanup { fs::path path; ~Cleanup() { std::error_code error; fs::remove(path, error); } } cleanup{path};
    options.boot_logo = path;
    check(!validate_boot_configuration(options).empty(), "Missing logo accepted");
    const auto put = [&](const std::string& bytes) { std::ofstream output(path, std::ios::binary | std::ios::trunc); output.write(bytes.data(), bytes.size()); };
    put(boot_test::png()); check(validate_boot_configuration(options).empty(), "Valid RGBA PNG rejected");
    options.lvgl = false; check(validate_boot_configuration(options).empty(), "Dormant portable logo rejected");
    put(boot_test::png(512,128)); check(validate_boot_configuration(options).empty(), "Maximum pixel count rejected");
    for (const auto dimensions : {std::pair<unsigned,unsigned>{513,1}, {1,513}, {512,129}}) {
        put(boot_test::png(dimensions.first, dimensions.second)); check(!validate_boot_configuration(options).empty(), "Oversized PNG accepted");
    }
    auto broken = boot_test::png(); broken[40] ^= 1; put(broken);
    check(!validate_boot_configuration(options).empty(), "PNG checksum corruption accepted");
    broken = boot_test::png(); broken.pop_back(); put(broken);
    check(!validate_boot_configuration(options).empty(), "Truncated PNG accepted");
    put(std::string(2u*1024u*1024u+1,'x')); check(!validate_boot_configuration(options).empty(), "Oversized file accepted");
    put("not a PNG"); check(!validate_boot_configuration(options).empty(), "Non-PNG accepted");
}
}
int main() {
    try { run(); std::cout << "Boot title, color, PNG integrity and bounded-image validation passed.\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

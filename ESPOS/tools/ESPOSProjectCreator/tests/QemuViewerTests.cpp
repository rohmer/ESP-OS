#include "QemuViewerFrame.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace espos::creator;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
std::vector<std::uint8_t> bytes(const std::string& header, std::initializer_list<std::uint8_t> pixels) {
    std::vector<std::uint8_t> result(header.begin(), header.end());
    result.insert(result.end(), pixels);
    return result;
}

void test_ppm_pixels_and_header() {
    QemuFrame frame;
    check(decode_qemu_frame(bytes("P6\n# Guest framebuffer\n2 1\n255\n", {255,0,3,10,13,32}), frame), "Valid P6 image was rejected");
    check(frame.width == 2 && frame.height == 1 && frame.pixels.size() == 2, "PPM geometry is wrong");
    check(frame.pixels[0] == 0xffff0003u && frame.pixels[1] == 0xff0a0d20u, "RGB channels or whitespace-valued pixels were corrupted");
    check(frame.visible(), "Non-black pixels must enable the guest viewer");
    check(decode_qemu_frame(bytes("P6\r\n1 1\r\n255\r\n", {0,0,0}), frame), "CRLF P6 header rejected");
    check(!frame.visible(), "Initial black framebuffer must not begin scripted touches");
}

void test_rejected_frames_preserve_last_image() {
    QemuFrame frame;
    check(decode_qemu_frame(bytes("P6\n1 1\n255\n", {1,2,3}), frame), "Initial image fixture failed");
    for (const auto& bad : {
        bytes("P3\n1 1\n255\n", {1,2,3}),
        bytes("P6\n0 1\n255\n", {1,2,3}),
        bytes("P6\n801 1\n255\n", {1,2,3}),
        bytes("P6\n1 601\n255\n", {1,2,3}),
        bytes("P6\n1 1\n65535\n", {1,2,3}),
        bytes("P6\n1 1\n255\n", {1,2}),
        bytes("P6\n1 1\n255\n", {1,2,3,4}),
        bytes("P6\n999999999999999999999 1\n255\n", {1,2,3})}) {
        check(!decode_qemu_frame(bad, frame), "Malformed or oversized PPM was accepted");
        check(frame.width == 1 && frame.height == 1 && frame.pixels == std::vector<std::uint32_t>{0xff010203u},
              "Invalid replacement erased the last complete guest image");
    }
    std::vector<std::uint8_t> too_big(800 * 600 * 3 + 4097, 0);
    check(!decode_qemu_frame(too_big, frame), "Unbounded framebuffer was accepted");
}

void test_pointer_letterbox_and_drag() {
    const auto viewport = qemu_viewport(1024, 600, 800, 480);
    check(viewport.x == 12 && viewport.y == 0 && viewport.width == 1000 && viewport.height == 600,
          "Guest image should be centered and keep its aspect ratio");
    const auto middle = qemu_touch_point(viewport, 800, 480, 512, 300);
    check(middle && middle->x == 400 && middle->y == 240, "Pointer scale does not match displayed pixels");
    check(!qemu_touch_point(viewport, 800, 480, 0, 300), "Letterboxing must not produce a new guest touch");
    check(!qemu_touch_point(viewport, 800, 480, 1012, 300), "Right letterbox boundary is off by one");
    const auto corner = qemu_touch_point(viewport, 800, 480, 1011, 599);
    check(corner && corner->x == 799 && corner->y == 479, "Last displayed pixel must map inside the guest");
    const auto drag = qemu_touch_point(viewport, 800, 480, -500, 900, true);
    check(drag && drag->x == 0 && drag->y == 479, "Held pointer dragged outside must clamp instead of wrapping");
    check(!qemu_touch_point({}, 800, 480, 0, 0), "Zero-size viewport must ignore touches");
    const auto resized = qemu_viewport(600, 1024, 800, 480);
    check(resized.width == 600 && resized.height == 360 && resized.y == 332, "Resizing must preserve pointer aspect mapping");
}

void test_file_read() {
    const auto temporary = std::filesystem::temp_directory_path() /
        ("espos-viewer-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ppm");
    const auto encoded = bytes("P6\n1 1\n255\n", {32,10,13});
    { std::ofstream out(temporary, std::ios::binary); out.write(reinterpret_cast<const char*>(encoded.data()), encoded.size()); }
    QemuFrame frame;
    const auto loaded = load_qemu_frame(temporary, frame);
    std::filesystem::remove(temporary);
    check(loaded && frame.pixels[0] == 0xff200a0du, "Reading the QMP framebuffer file corrupted pixels");
    check(!load_qemu_frame(temporary, frame) && frame.pixels[0] == 0xff200a0du, "Missing file must retain previous frame");
}
}

int main() {
    try {
        test_ppm_pixels_and_header();
        test_rejected_frames_preserve_last_image();
        test_pointer_letterbox_and_drag();
        test_file_read();
        std::cout << "QEMU framebuffer decoding, bounded replacements, letterbox mapping and held-touch tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

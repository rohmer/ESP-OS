#include "QemuViewer.h"
#include "QemuViewerFrame.h"
#include "DesktopHost.h"

#include <lvgl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <SDL.h>
#endif

namespace espos::creator {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

std::uint32_t viewer_tick() {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}
void flush_memory(lv_display_t* display, const lv_area_t*, std::uint8_t*) { lv_display_flush_ready(display); }

struct FramePump {
    std::atomic_bool stop{false};
    std::mutex mutex;
    std::optional<QemuFrame> pending;
    std::thread worker;
    explicit FramePump(const std::filesystem::path& file) : worker([this, file] {
        std::filesystem::file_time_type previous{};
        while (!stop) {
            std::error_code error;
            const auto stamp = std::filesystem::last_write_time(file, error);
            if (!error && stamp != previous) {
                QemuFrame frame;
                if (load_qemu_frame(file, frame)) {
                    previous = stamp;
                    std::lock_guard<std::mutex> lock(mutex);
                    pending = std::move(frame); // Keep only the latest complete frame.
                }
            }
            std::this_thread::sleep_for(20ms);
        }
    }) {}
    ~FramePump() { stop = true; if (worker.joinable()) worker.join(); }
    std::optional<QemuFrame> take() {
        std::lock_guard<std::mutex> lock(mutex);
        auto result = std::move(pending);
        pending.reset();
        return result;
    }
};

struct ScriptPoint { std::uint64_t milliseconds; int x, y; bool down; };
std::vector<ScriptPoint> read_script(const std::filesystem::path& file) {
    if (file.empty()) return {};
    std::ifstream input(file);
    if (!input) throw std::runtime_error("Cannot read viewer input script: " + file.u8string());
    std::vector<ScriptPoint> script;
    std::string line;
    while (std::getline(input, line)) {
        if (line.find_first_not_of(" \t\r") == std::string::npos || line[line.find_first_not_of(" \t\r")] == '#') continue;
        std::istringstream row(line);
        std::uint64_t time;
        int x, y, down;
        std::string extra;
        if (!(row >> time >> x >> y >> down) || row >> extra || down < 0 || down > 1 ||
            time > 600000 || x < -32768 || x > 32767 || y < -32768 || y > 32767 ||
            (!script.empty() && time < script.back().milliseconds) || script.size() >= 10000)
            throw std::runtime_error("Viewer input rows must be ordered milliseconds, host x, host y, and pressed 0/1.");
        script.push_back({time, x, y, down != 0});
    }
    return script;
}

struct ViewerState {
    lv_obj_t *screen{}, *image{}, *waiting{};
    QemuFrame frame;
    lv_image_dsc_t descriptor{};
    bool pressed = false;
    bool ignored_gesture = false;
    QemuPoint last;
    Clock::time_point last_sent{};
    lv_point_t scripted_point{};
    bool scripted_down = false;

    void emit(bool down, int x, int y) {
        if (down && frame.pixels.empty()) return;
        const auto viewport = qemu_viewport(lv_obj_get_width(screen), lv_obj_get_height(screen), frame.width, frame.height);
        auto point = qemu_touch_point(viewport, frame.width, frame.height, x, y, pressed);
        if (down && !point) return; // A new touch in letterboxing is not on the guest screen.
        if (!down && !pressed) return;
        if (point) last = *point;
        pressed = down;
        last_sent = Clock::now();
        std::cout << "T " << last.x << ' ' << last.y << ' ' << (down ? 1 : 0) << '\n' << std::flush;
    }
    void release() {
        if (!pressed) return;
        pressed = false;
        std::cout << "T " << last.x << ' ' << last.y << " 0\n" << std::flush;
    }
    void heartbeat() {
        if (pressed && Clock::now() - last_sent >= 500ms) {
            last_sent = Clock::now();
            std::cout << "T " << last.x << ' ' << last.y << " 1\n" << std::flush;
        }
    }
    void present(QemuFrame next) {
        lv_image_set_src(image, nullptr);
        frame = std::move(next);
        descriptor = {};
        descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
        descriptor.header.cf = LV_COLOR_FORMAT_XRGB8888;
        descriptor.header.w = frame.width;
        descriptor.header.h = frame.height;
        descriptor.header.stride = frame.width * 4;
        descriptor.data_size = static_cast<std::uint32_t>(frame.pixels.size() * 4);
        descriptor.data = reinterpret_cast<const std::uint8_t*>(frame.pixels.data());
        lv_image_set_src(image, &descriptor);
        lv_obj_set_hidden(waiting, frame.visible());
        lv_obj_invalidate(image);
    }
};

void pointer_event(lv_event_t* event) {
    auto& state = *static_cast<ViewerState*>(lv_event_get_user_data(event));
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESS_LOST) { state.release(); state.ignored_gesture = false; return; }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED) return;
    const auto* input = lv_event_get_indev(event);
    if (!input) return;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    if (code == LV_EVENT_PRESSED) {
        const auto viewport = qemu_viewport(lv_obj_get_width(state.screen), lv_obj_get_height(state.screen),
                                           state.frame.width, state.frame.height);
        state.ignored_gesture = !qemu_touch_point(viewport, state.frame.width, state.frame.height, point.x, point.y);
    }
    if (state.ignored_gesture) {
        if (code == LV_EVENT_RELEASED) state.ignored_gesture = false;
        return;
    }
    state.emit(code != LV_EVENT_RELEASED, point.x, point.y);
}

void script_read(lv_indev_t* input, lv_indev_data_t* data) {
    auto& state = *static_cast<ViewerState*>(lv_indev_get_user_data(input));
    data->point = state.scripted_point;
    data->state = state.scripted_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool window_focused() {
#ifdef _WIN32
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
#else
    return SDL_GetKeyboardFocus() != nullptr;
#endif
}
} // namespace

int run_qemu_viewer(const std::filesystem::path& frame_file, bool headless,
    const std::filesystem::path& screenshot, const std::filesystem::path& input_script) {
    const auto script = read_script(input_script);
    lv_init();
    std::vector<std::uint8_t> pixels;
    lv_display_t* memory_display = nullptr;
    if (headless) {
        lv_tick_set_cb(viewer_tick);
        memory_display = lv_display_create(1024, 600);
        pixels.resize(1024 * 600 * 4);
        lv_display_set_color_format(memory_display, LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_buffers(memory_display, pixels.data(), nullptr, static_cast<std::uint32_t>(pixels.size()), LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(memory_display, flush_memory);
    } else if (!create_desktop(1024, 600, "ESP-OS QEMU Keyboard - mouse simulates touch")) {
        throw std::runtime_error("Unable to open the QEMU keyboard viewer window");
    }

    ViewerState state;
    lv_lock();
    state.screen = lv_screen_active();
    lv_obj_set_style_bg_color(state.screen, lv_color_hex(0x17283e), 0);
    lv_obj_set_style_pad_all(state.screen, 0, 0);
    lv_obj_set_scrollable(state.screen, false);
    lv_obj_set_clickable(state.screen, true);
    lv_obj_add_event_cb(state.screen, pointer_event, LV_EVENT_ALL, &state);
    state.image = lv_image_create(state.screen);
    lv_obj_set_size(state.image, LV_PCT(100), LV_PCT(100));
    lv_image_set_inner_align(state.image, LV_IMAGE_ALIGN_CONTAIN);
    lv_obj_set_clickable(state.image, false);
    state.waiting = lv_label_create(state.screen);
    lv_label_set_text(state.waiting, "Waiting for the ESP-OS keyboard...");
    lv_obj_set_style_text_color(state.waiting, lv_color_hex(0xffffff), 0);
    lv_obj_center(state.waiting);
    lv_indev_t* synthetic = nullptr;
    if (!input_script.empty()) {
        synthetic = lv_indev_create();
        lv_indev_set_type(synthetic, LV_INDEV_TYPE_POINTER);
        lv_indev_set_display(synthetic, lv_display_get_default());
        lv_indev_set_user_data(synthetic, &state);
        lv_indev_set_read_cb(synthetic, script_read);
    }
    lv_obj_update_layout(state.screen);
    lv_unlock();

    FramePump pump(frame_file);
    const auto started = Clock::now();
    auto ready_at = Clock::time_point{};
    std::size_t next_point = 0;
    int result = 0;
    while (headless || desktop_running()) {
        auto next_frame = pump.take();
        lv_lock();
        if (next_frame) state.present(std::move(*next_frame));
        if (ready_at == Clock::time_point{} && state.frame.visible()) {
            ready_at = Clock::now();
            std::cout << "QEMU_VIEWER_READY\n" << std::flush;
        }
        const auto now = Clock::now();
        if (synthetic && ready_at != Clock::time_point{}) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - ready_at).count();
            while (next_point < script.size() && script[next_point].milliseconds <= static_cast<std::uint64_t>(elapsed)) {
                const auto& point = script[next_point++];
                state.scripted_point = {point.x, point.y};
                state.scripted_down = point.down;
                lv_indev_read(synthetic);
            }
        } else if (!headless && state.pressed && !window_focused()) state.release();
        state.heartbeat();
        lv_unlock();
        lv_timer_handler();

        const auto final_input = script.empty() ? 0 : script.back().milliseconds;
        const auto settle = input_script.empty() ? 500ms : std::chrono::milliseconds(final_input + 250);
        if (ready_at != Clock::time_point{} && now - ready_at >= settle &&
            ((!screenshot.empty()) || !input_script.empty())) {
            if (!screenshot.empty() && !save_screenshot(screenshot)) {
                std::cerr << "Unable to save QEMU viewer screenshot\n";
                result = 1;
            }
            break;
        }
        if ((headless || !screenshot.empty() || !input_script.empty()) && now - started > 90s) {
            std::cerr << "Timed out waiting for QEMU keyboard pixels\n";
            result = 1;
            break;
        }
        std::this_thread::sleep_for(5ms);
    }
    lv_lock();
    state.release();
    lv_obj_remove_event_cb_with_user_data(state.screen, pointer_event, &state);
    if (synthetic) lv_indev_delete(synthetic);
    lv_image_set_src(state.image, nullptr);
    lv_unlock();
    if (!headless) close_desktop();
    else lv_display_delete(memory_display);
    std::cout << "QEMU_VIEWER_CLOSED\n" << std::flush;
    return result;
}
} // namespace espos::creator

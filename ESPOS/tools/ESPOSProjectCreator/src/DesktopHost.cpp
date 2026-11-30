#include "DesktopHost.h"

#include <lvgl.h>

#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 6
#error ESPOS Project Creator requires LVGL 9.6
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include "../resources/resource.h"
#else
#include <SDL.h>
#include "../assets/ProjectCreatorIconRgba.h"
#endif

namespace espos::creator {
namespace {
std::atomic<bool> running{false};
lv_display_t* desktop_display = nullptr;
#ifdef _WIN32
HWND desktop_window = nullptr;
std::atomic<WNDPROC> original_window_proc{nullptr};
std::atomic<bool> closing{false};

void set_window_icon(HWND window)
{
    const auto module = GetModuleHandleW(nullptr);
    if (!module) return;
    const auto apply = [&](WPARAM kind, int width, int height) {
        // Resource-backed shared icons live with the executable. Leave the
        // window's existing icon in place if this resource is unavailable.
        const auto icon = static_cast<HICON>(LoadImageW(module,
            MAKEINTRESOURCEW(IDI_ESPOS_PROJECT_CREATOR), IMAGE_ICON, width, height, LR_SHARED));
        if (icon) SendMessageW(window, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon));
    };
    apply(ICON_BIG, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    apply(ICON_SMALL, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
}

LRESULT CALLBACK desktop_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_CLOSE && !closing.load()) {
        running.store(false);
        return 0;
    }
    const auto original = original_window_proc.load();
    return original ? CallWindowProcW(original, window, message, wparam, lparam)
                    : DefWindowProcW(window, message, wparam, lparam);
}
#else
std::atomic<std::uint32_t> desktop_window_id{0};

void set_window_icon(SDL_Window* window)
{
    if (!window) return;
    auto* icon = SDL_CreateRGBSurfaceWithFormatFrom(
        const_cast<std::uint8_t*>(assets::project_creator_icon_rgba),
        assets::project_creator_icon_width, assets::project_creator_icon_height,
        32, assets::project_creator_icon_width * 4, SDL_PIXELFORMAT_RGBA32);
    if (!icon) return;
    SDL_SetWindowIcon(window, icon);
    SDL_FreeSurface(icon); // SDL copied the icon; the wrapped RGBA bytes are static.
}

int SDLCALL desktop_event_filter(void*, SDL_Event* event)
{
    if (event->type == SDL_QUIT ||
        (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_CLOSE &&
         event->window.windowID == desktop_window_id.load())) {
        running.store(false);
        return 0;
    }
    return 1;
}
#endif

std::uint32_t steady_tick()
{
    static const auto epoch = std::chrono::steady_clock::now();
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - epoch).count());
}

void display_deleted(lv_event_t*)
{
    running.store(false);
    desktop_display = nullptr;
}

void write_u16(std::ostream& out, std::uint16_t value)
{
    const char bytes[] = {static_cast<char>(value), static_cast<char>(value >> 8)};
    out.write(bytes, sizeof bytes);
}

void write_u32(std::ostream& out, std::uint32_t value)
{
    const char bytes[] = {static_cast<char>(value), static_cast<char>(value >> 8),
                          static_cast<char>(value >> 16), static_cast<char>(value >> 24)};
    out.write(bytes, sizeof bytes);
}
} // namespace

bool create_desktop(int width, int height, const char* title)
{
    lv_tick_set_cb(steady_tick);
#ifdef _WIN32
    const int title_size = MultiByteToWideChar(CP_UTF8, 0, title, -1, nullptr, 0);
    if (title_size <= 0) return false;
    std::vector<wchar_t> wide_title(static_cast<std::size_t>(title_size));
    MultiByteToWideChar(CP_UTF8, 0, title, -1, wide_title.data(), title_size);
    // This function synchronizes with WM_CREATE on LVGL's window thread.
    desktop_display = lv_windows_create_display(wide_title.data(), width, height,
                                                100, true, false);
    if (!desktop_display) return false;
    desktop_window = lv_windows_get_display_window_handle(desktop_display);
    if (!desktop_window || !IsWindow(desktop_window)) return false;
    set_window_icon(desktop_window);
    original_window_proc.store(reinterpret_cast<WNDPROC>(
        GetWindowLongPtrW(desktop_window, GWLP_WNDPROC)));
    closing.store(false);
    running.store(true);
    SetLastError(0);
    if (!SetWindowLongPtrW(desktop_window, GWLP_WNDPROC,
                           reinterpret_cast<LONG_PTR>(desktop_window_proc)) && GetLastError()) {
        SendMessageW(desktop_window, WM_CLOSE, 0, 0);
        desktop_window = nullptr;
        desktop_display = nullptr;
        running.store(false);
        return false;
    }
    lv_lock();
    lv_display_set_default(desktop_display);
    lv_windows_acquire_pointer_indev(desktop_display);
    auto* keyboard = lv_windows_acquire_keypad_indev(desktop_display);
    if (keyboard) lv_indev_set_group(keyboard, lv_group_get_default());
    auto* encoder = lv_windows_acquire_encoder_indev(desktop_display);
    if (encoder) lv_indev_set_group(encoder, lv_group_get_default());
#else
    desktop_display = lv_sdl_window_create(width, height);
    if (!desktop_display) return false;
    running.store(true);
    desktop_window_id.store(SDL_GetWindowID(lv_sdl_window_get_window(desktop_display)));
    SDL_SetEventFilter(desktop_event_filter, nullptr);
    lv_sdl_window_set_title(desktop_display, title);
    set_window_icon(lv_sdl_window_get_window(desktop_display));
    lv_sdl_window_set_resizeable(desktop_display, true);
    lv_display_set_default(desktop_display);
    if (!lv_group_get_default()) lv_group_set_default(lv_group_create());
    lv_sdl_mouse_create();
    auto* keyboard = lv_sdl_keyboard_create();
    if (keyboard) lv_indev_set_group(keyboard, lv_group_get_default());
    auto* encoder = lv_sdl_mousewheel_create();
    if (encoder) lv_indev_set_group(encoder, lv_group_get_default());
    // SDL initializes its own tick callback while creating the window.
    lv_tick_set_cb(steady_tick);
    lv_lock();
#endif
    lv_display_add_event_cb(desktop_display, display_deleted, LV_EVENT_DELETE, nullptr);
    lv_unlock();
    return true;
}

void desktop_tick()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

bool desktop_running()
{
#ifdef _WIN32
    return running.load() && desktop_window && IsWindow(desktop_window);
#else
    return running.load();
#endif
}

void close_desktop()
{
#ifdef _WIN32
    closing.store(true);
    if (desktop_window && IsWindow(desktop_window)) {
        SendMessageW(desktop_window, WM_CLOSE, 0, 0);
    }
    desktop_window = nullptr;
#else
    SDL_SetEventFilter(nullptr, nullptr);
    if (desktop_display) lv_display_delete(desktop_display);
    lv_sdl_quit();
#endif
    running.store(false);
}

bool save_screenshot(const std::filesystem::path& destination)
{
    lv_lock();
    auto* screen = lv_screen_active();
    if (!screen) {
        lv_unlock();
        return false;
    }
    lv_obj_update_layout(screen);
    auto* snapshot = lv_snapshot_take(screen, LV_COLOR_FORMAT_ARGB8888);
    lv_unlock();
    if (!snapshot) return false;

    const std::uint32_t width = snapshot->header.w;
    const std::uint32_t height = snapshot->header.h;
    const std::uint32_t pixel_bytes = width * height * 4;
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (out) {
        out.put('B'); out.put('M');
        write_u32(out, 54 + pixel_bytes);
        write_u16(out, 0); write_u16(out, 0); write_u32(out, 54);
        write_u32(out, 40); write_u32(out, width); write_u32(out, height);
        write_u16(out, 1); write_u16(out, 32); write_u32(out, 0);
        write_u32(out, pixel_bytes); write_u32(out, 2835); write_u32(out, 2835);
        write_u32(out, 0); write_u32(out, 0);
        // BMP stores rows bottom-up; LVGL ARGB8888 bytes are B,G,R,A.
        for (std::uint32_t row = height; row > 0; --row) {
            const auto* pixels = snapshot->data + (row - 1) * snapshot->header.stride;
            out.write(reinterpret_cast<const char*>(pixels), static_cast<std::streamsize>(width) * 4);
        }
    }
    const bool saved = static_cast<bool>(out);
    lv_lock();
    lv_draw_buf_destroy(snapshot);
    lv_unlock();
    return saved;
}

} // namespace espos::creator

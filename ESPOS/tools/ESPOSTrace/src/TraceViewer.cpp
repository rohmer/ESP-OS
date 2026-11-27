#include "TraceViewer.h"
#include "TraceModel.h"
#include "TraceSocket.h"
#include "HostProcess.h"
#include "SerialMonitor.h"
#include <lvgl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <iomanip>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

namespace espos::trace {
namespace {
constexpr uint32_t ink = 0x17283e, muted = 0x60748a, accent = 0x087f8c;
constexpr std::size_t pending_limit = 2 * 1024 * 1024;
constexpr int lane_height = 28, axis_height = 34, label_width = 184;
lv_obj_t* label(lv_obj_t* parent, const std::string& value, const lv_font_t* font = &lv_font_montserrat_14) {
    auto* object = lv_label_create(parent);
    lv_label_set_text(object, value.c_str());
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(ink), 0);
    return object;
}
lv_obj_t* column(lv_obj_t* parent, int padding = 0) {
    auto* object = lv_obj_create(parent);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(object, padding, 0);
    lv_obj_set_style_pad_row(object, 8, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollable(object, false);
    return object;
}
lv_obj_t* row(lv_obj_t* parent) {
    auto* object = column(parent);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(object, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(object, 8, 0);
    return object;
}
lv_obj_t* card(lv_obj_t* parent, int padding = 12) {
    auto* object = column(parent, padding);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, 10, 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0xdce5ee), 0);
    return object;
}
std::string milliseconds(std::uint64_t us) {
    std::ostringstream out; out << std::fixed << std::setprecision(3) << static_cast<long double>(us) / 1000;
    return out.str();
}
std::string percentage(double value) {
    std::ostringstream out; out << std::fixed << std::setprecision(1) << value << '%'; return out.str();
}
uint32_t task_color(std::uint64_t key) {
    constexpr uint32_t colors[] = {0x36b8b0,0x5ca7f2,0xf4bb56,0xe77e9f,0x9e8ae8,0x7bc96f,0xf18b5a,0x71c8e4};
    return colors[(key ? key - 1 : 0) % (sizeof colors / sizeof colors[0])];
}
std::filesystem::path choose_file(bool save, const std::filesystem::path& initial) {
#ifdef _WIN32
    wchar_t path[32768]{};
    const auto wide = initial.wstring();
    if (wide.size() < std::size(path)) std::copy(wide.begin(), wide.end(), path);
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof dialog;
    dialog.hwndOwner = lv_windows_get_display_window_handle(lv_display_get_default());
    dialog.lpstrFile = path; dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrFilter = L"ESP-OS trace (*.etrace;*.log)\0*.etrace;*.log\0All files\0*.*\0";
    dialog.lpstrDefExt = L"etrace";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) ? std::filesystem::path(path) : std::filesystem::path{};
#else
    (void)save; (void)initial; return {};
#endif
}
}

struct TraceViewer::Impl {
    TraceModel model;
    Analysis analysis;
    lv_group_t* group{};
    lv_obj_t *path{}, *ports{}, *baud{}, *connect{}, *disconnect{}, *connection_status{}, *summary{}, *diagnostics{};
    lv_obj_t *qemu_port{}, *qemu_connect{}, *qemu_disconnect{};
    lv_obj_t *timeline{}, *timeline_scroll{}, *window_label{}, *task_filter{}, *hide_idle{}, *show_markers{}, *follow{}, *task_table{}, *event_table{}, *inspector{};
    std::vector<espos::creator::SerialPort> serial_ports;
    std::vector<unsigned> rates;
    std::string preferred_port;
    std::vector<std::uint64_t> filter_keys{0}, visible_sequences;
    std::string task_choices;
    std::map<std::pair<std::uint32_t,std::uint64_t>,int> lanes;
    std::vector<std::pair<std::uint32_t,std::uint64_t>> lane_keys;
    std::uint64_t begin = 0, end = 1, selected_task = 0, last_session = 0;
    std::uint64_t selection_anchor = 0, selection_end = 0;
    bool auto_fit = true, dragging = false, has_selection = false, data_dirty = false;
    std::atomic_bool stop{true}, worker_done{true};
    std::thread worker;
    std::mutex mutex;
    std::string pending, worker_error;
    bool worker_connected = false;
    bool qemu_connection = false;
    std::uint64_t dropped_bytes = 0;
    std::uint64_t displayed_dropped_bytes = 0;
    std::string connection_text;
    std::chrono::steady_clock::time_point refresh_due{};

    explicit Impl(std::string port, unsigned speed) : preferred_port(std::move(port)) {
        build(speed);
        refresh_ports();
        refresh();
    }
    ~Impl() {
        stop = true;
        if (worker.joinable()) worker.join();
        for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
            if (lv_indev_get_group(input) == group) lv_indev_set_group(input, nullptr);
        if (lv_group_get_default() == group) lv_group_set_default(nullptr);
        lv_group_delete(group);
    }
    lv_obj_t* button(lv_obj_t* parent, const char* text, void (*callback)(Impl&)) {
        auto* object = lv_button_create(parent);
        lv_obj_set_size(object, LV_SIZE_CONTENT, 34);
        lv_obj_set_style_bg_color(object, lv_color_hex(accent), 0);
        lv_obj_set_style_shadow_width(object, 0, 0);
        lv_obj_set_style_radius(object, 7, 0);
        auto* caption = label(object, text);
        lv_obj_set_style_text_color(caption, lv_color_hex(0xffffff), 0);
        lv_obj_center(caption);
        // Each button owns its action; avoid casts between function and object pointers.
        actions.push_back({this, callback});
        lv_obj_add_event_cb(object, [](lv_event_t* e) {
            auto* action = static_cast<Action*>(lv_event_get_user_data(e)); action->callback(*action->self);
        }, LV_EVENT_CLICKED, &actions.back());
        return object;
    }
    struct Action { Impl* self; void (*callback)(Impl&); };
    std::deque<Action> actions;
    void build(unsigned speed) {
        group = lv_group_create(); lv_group_set_default(group);
        for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
            if (lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) lv_indev_set_group(input, group);
        auto* screen = lv_screen_active();
        lv_obj_set_style_bg_color(screen, lv_color_hex(0xf1f5f9), 0);
        lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
        lv_obj_set_style_pad_all(screen, 18, 0);
        lv_obj_set_style_pad_row(screen, 10, 0);
        lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scrollable(screen, false);
        auto* heading = row(screen);
        auto* title = label(heading, "ESP-OS Trace", &lv_font_montserrat_28);
        lv_obj_set_flex_grow(title, 1);
        label(heading, "Task scheduling and application events");

        auto* controls = card(screen, 10);
        auto* files = row(controls);
        path = lv_textarea_create(files);
        lv_textarea_set_one_line(path, true);
        lv_textarea_set_placeholder_text(path, "Trace file (.etrace) or captured serial log");
        lv_obj_set_size(path, 0, 34); lv_obj_set_flex_grow(path, 1);
        button(files, "Open...", [](Impl& s) { s.open(); });
        button(files, "Save...", [](Impl& s) { s.save(); });
        button(files, "Demo", [](Impl& s) { s.demo(); });
        auto* serial = row(controls);
        label(serial, "Serial");
        ports = lv_dropdown_create(serial); lv_obj_set_size(ports, 310, 34);
        button(serial, "Refresh", [](Impl& s) { s.refresh_ports(); });
        baud = lv_dropdown_create(serial); lv_obj_set_size(baud, 130, 34);
        rates = espos::creator::serial_baud_rates();
        std::string choices; unsigned selected = 0;
        for (std::size_t i = 0; i < rates.size(); ++i) {
            if (i) choices += '\n'; choices += std::to_string(rates[i]);
            if (rates[i] == speed) selected = static_cast<unsigned>(i);
        }
        lv_dropdown_set_options(baud, choices.c_str()); lv_dropdown_set_selected(baud, selected);
        connect = button(serial, "Connect", [](Impl& s) { s.start_serial(); });
        disconnect = button(serial, "Disconnect", [](Impl& s) { s.stop_serial(); });
        connection_status = label(serial, "Disconnected");
        lv_obj_set_width(connection_status, 0); lv_obj_set_flex_grow(connection_status, 1);
        auto* qemu = row(controls);
        label(qemu, "QEMU 127.0.0.1 port");
        qemu_port = lv_textarea_create(qemu);
        lv_textarea_set_one_line(qemu_port, true);
        lv_textarea_set_accepted_chars(qemu_port, "0123456789");
        lv_textarea_set_max_length(qemu_port, 5);
        lv_textarea_set_placeholder_text(qemu_port, "Port");
        lv_textarea_set_text(qemu_port, "45678");
        lv_obj_set_size(qemu_port, 100, 34);
        qemu_connect = button(qemu, "Connect QEMU", [](Impl& s) { s.start_qemu_input(); });
        qemu_disconnect = button(qemu, "Disconnect", [](Impl& s) { s.stop_serial(); });
        lv_obj_add_state(qemu_disconnect, LV_STATE_DISABLED);
        auto* qemu_hint = label(qemu, "Use the trace port printed by QEMU, or launch from Project Creator.");
        lv_obj_set_width(qemu_hint, 0); lv_obj_set_flex_grow(qemu_hint, 1);
        summary = label(screen, "Open a capture, load the demo, or connect to a tracing-enabled ESP-OS device.");
        lv_obj_set_width(summary, LV_PCT(100));
        auto* navigation = row(screen);
        button(navigation, "+ Zoom", [](Impl& s) { s.zoom(0.5); });
        button(navigation, "- Zoom", [](Impl& s) { s.zoom(2); });
        button(navigation, "Fit", [](Impl& s) { s.fit(); s.refresh(); });
        button(navigation, "<", [](Impl& s) { s.pan(-1); });
        button(navigation, ">", [](Impl& s) { s.pan(1); });
        hide_idle = lv_checkbox_create(navigation); lv_checkbox_set_text(hide_idle, "Hide idle");
        show_markers = lv_checkbox_create(navigation); lv_checkbox_set_text(show_markers, "Markers");
        lv_obj_add_state(show_markers, LV_STATE_CHECKED);
        follow = lv_checkbox_create(navigation); lv_checkbox_set_text(follow, "Follow live");
        lv_obj_add_state(follow, LV_STATE_CHECKED);
        task_filter = lv_dropdown_create(navigation); lv_obj_set_size(task_filter, 225, 34);
        lv_dropdown_set_options(task_filter, "All tasks");
        lv_obj_add_event_cb(task_filter, [](lv_event_t* e) {
            auto& s = *static_cast<Impl*>(lv_event_get_user_data(e));
            auto index = lv_dropdown_get_selected(s.task_filter);
            s.selected_task = index < s.filter_keys.size() ? s.filter_keys[index] : 0; s.refresh();
        }, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(hide_idle, [](lv_event_t* e) { static_cast<Impl*>(lv_event_get_user_data(e))->refresh(); }, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(show_markers, [](lv_event_t* e) { lv_obj_invalidate(static_cast<Impl*>(lv_event_get_user_data(e))->timeline); }, LV_EVENT_VALUE_CHANGED, this);
        window_label = label(screen, "Visible range: none");
        lv_obj_set_width(window_label, LV_PCT(100));

        timeline_scroll = lv_obj_create(screen);
        lv_obj_set_size(timeline_scroll, LV_PCT(100), 300);
        lv_obj_set_style_pad_all(timeline_scroll, 0, 0);
        lv_obj_set_style_border_width(timeline_scroll, 0, 0);
        lv_obj_set_style_bg_color(timeline_scroll, lv_color_hex(0x152535), 0);
        lv_obj_set_scroll_dir(timeline_scroll, LV_DIR_VER);
        timeline = lv_obj_create(timeline_scroll);
        lv_obj_set_size(timeline, LV_PCT(100), 250);
        lv_obj_set_style_pad_all(timeline, 0, 0); lv_obj_set_style_border_width(timeline, 0, 0);
        lv_obj_set_style_bg_opa(timeline, LV_OPA_TRANSP, 0);
        lv_obj_set_scrollable(timeline, false); lv_obj_set_clickable(timeline, true);
        lv_obj_add_event_cb(timeline, draw_event, LV_EVENT_DRAW_MAIN, this);
        lv_obj_add_event_cb(timeline, pointer_event, LV_EVENT_ALL, this);
        diagnostics = label(screen, "No capture loaded. Device and host losses are reported here.");
        lv_obj_set_width(diagnostics, LV_PCT(100));
        auto* lower = row(screen); lv_obj_set_height(lower, 0); lv_obj_set_flex_grow(lower, 1);
        auto* tasks = card(lower, 10); lv_obj_set_size(tasks, 370, LV_PCT(100));
        label(tasks, "Task CPU - visible range", &lv_font_montserrat_16);
        task_table = lv_table_create(tasks); lv_obj_set_size(task_table, LV_PCT(100), 0); lv_obj_set_flex_grow(task_table, 1);
        lv_table_set_column_count(task_table, 3);
        lv_obj_set_style_pad_all(task_table, 8, LV_PART_ITEMS);
        lv_table_set_column_width(task_table, 0, 156); lv_table_set_column_width(task_table, 1, 100); lv_table_set_column_width(task_table, 2, 80);
        auto* events = card(lower, 10); lv_obj_set_size(events, 0, LV_PCT(100)); lv_obj_set_flex_grow(events, 1);
        label(events, "Latest events - click a row to inspect", &lv_font_montserrat_16);
        event_table = lv_table_create(events); lv_obj_set_size(event_table, LV_PCT(100), 0); lv_obj_set_flex_grow(event_table, 1);
        lv_obj_set_style_pad_all(event_table, 8, LV_PART_ITEMS);
        lv_table_set_column_count(event_table, 5);
        const int event_widths[] = {100, 60, 165, 100, 500};
        for (uint32_t i = 0; i < 5; ++i) lv_table_set_column_width(event_table, i, event_widths[i]);
        lv_obj_add_event_cb(event_table, [](lv_event_t* e) { static_cast<Impl*>(lv_event_get_user_data(e))->inspect_event(); }, LV_EVENT_VALUE_CHANGED, this);
        inspector = label(screen, "Click a run, or drag across the timeline to measure an interval.");
        lv_obj_set_width(inspector, LV_PCT(100));
    }
    bool wanted(const Task* task) const {
        if (selected_task && (!task || task->key != selected_task)) return false;
        return !task || !lv_obj_has_state(hide_idle, LV_STATE_CHECKED) || !task->idle;
    }
    void refresh_ports() {
        if (worker.joinable()) return;
        if (!serial_ports.empty()) {
            auto selected = lv_dropdown_get_selected(ports);
            if (selected < serial_ports.size()) preferred_port = serial_ports[selected].device;
        }
        serial_ports = espos::creator::enumerate_serial_ports();
        if (!preferred_port.empty() && std::none_of(serial_ports.begin(), serial_ports.end(), [&](const auto& p) { return p.device == preferred_port; }))
            serial_ports.insert(serial_ports.begin(), {preferred_port, "selected device"});
        std::string choices; unsigned selected = 0;
        for (std::size_t i = 0; i < serial_ports.size(); ++i) {
            if (i) choices += '\n'; choices += serial_ports[i].device + "  " + serial_ports[i].description;
            if (serial_ports[i].device == preferred_port) selected = static_cast<unsigned>(i);
        }
        lv_dropdown_set_options(ports, choices.empty() ? "No serial ports found" : choices.c_str());
        lv_dropdown_set_selected(ports, selected);
        lv_obj_set_state(connect, LV_STATE_DISABLED, serial_ports.empty());
        lv_obj_add_state(disconnect, LV_STATE_DISABLED);
    }
    void start_serial() {
        if (!stop) return;
        if (worker.joinable()) worker.join();
        const auto index = lv_dropdown_get_selected(ports), rate = lv_dropdown_get_selected(baud);
        if (index >= serial_ports.size() || rate >= rates.size()) return;
        preferred_port = serial_ports[index].device;
        qemu_connection = false;
        prepare_connection();
        const auto options = espos::creator::SerialMonitorOptions{preferred_port, rates[rate]};
        worker = std::thread([this, options] {
            try {
                espos::creator::monitor_serial(options, [this](const std::string& bytes) { receive(bytes); },
                    [this] { did_connect(); }, stop);
            } catch (const std::exception& error) { std::lock_guard<std::mutex> lock(mutex); worker_error = error.what(); }
            worker_done = true;
        });
    }
    void receive(const std::string& bytes) {
        std::lock_guard<std::mutex> lock(mutex);
        if (bytes.size() <= pending_limit - pending.size()) pending += bytes;
        else dropped_bytes += bytes.size();
    }
    void did_connect() {
        std::lock_guard<std::mutex> lock(mutex); worker_connected = true;
    }
    void connection_controls(bool active) {
        lv_obj_set_state(connect, LV_STATE_DISABLED, active || serial_ports.empty());
        lv_obj_set_state(disconnect, LV_STATE_DISABLED, !active || qemu_connection);
        lv_obj_set_state(qemu_connect, LV_STATE_DISABLED, active);
        lv_obj_set_state(qemu_disconnect, LV_STATE_DISABLED, !active || !qemu_connection);
        for (auto* field : {ports, baud, qemu_port}) lv_obj_set_state(field, LV_STATE_DISABLED, active);
    }
    void prepare_connection() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            pending.clear(); worker_error.clear(); worker_connected = false; dropped_bytes = 0;
        }
        model.clear(); last_session = 0; fit(); refresh();
        lv_obj_add_state(follow, LV_STATE_CHECKED);
        stop = false; worker_done = false;
        connection_text = qemu_connection ? "Connecting to QEMU..." : "Connecting...";
        lv_label_set_text(connection_status, connection_text.c_str());
        connection_controls(true);
    }
    void start_qemu_input() {
        const std::string value = lv_textarea_get_text(qemu_port);
        unsigned port = 0;
        for (const char c : value) {
            if (c < '0' || c > '9' || port > 6553) { port = 0; break; }
            port = port * 10 + static_cast<unsigned>(c - '0');
        }
        if (!port || port > 65535) {
            lv_label_set_text(connection_status, "Enter a QEMU trace port from 1 to 65535."); return;
        }
        start_qemu(port);
    }
    void start_qemu(unsigned port) {
        if (!port || port > 65535) throw std::invalid_argument("QEMU port must be from 1 to 65535");
        if (!stop) return;
        if (worker.joinable()) worker.join();
        lv_textarea_set_text(qemu_port, std::to_string(port).c_str());
        qemu_connection = true;
        prepare_connection();
        worker = std::thread([this, port] {
            try {
                monitor_qemu(static_cast<std::uint16_t>(port), [this](const std::string& bytes) { receive(bytes); },
                    [this] { did_connect(); }, stop);
            } catch (const std::exception& error) { std::lock_guard<std::mutex> lock(mutex); worker_error = error.what(); }
            worker_done = true;
        });
    }
    void stop_serial() { stop = true; }
    void poll() {
        std::string chunk, error; bool connected; std::uint64_t lost;
        {
            std::lock_guard<std::mutex> lock(mutex);
            chunk.swap(pending); error = worker_error; connected = worker_connected; lost = dropped_bytes;
        }
        if (!chunk.empty()) {
            model.feed(chunk);
            data_dirty = true;
            if (last_session != model.header().session) {
                last_session = model.header().session; auto_fit = true; selected_task = 0;
                refresh_due = {}; // Rebuild immediately when a reboot changes the dictionary.
            }
        }
        if (worker.joinable() && worker_done) {
            worker.join(); stop = true; model.finish();
            connection_controls(false);
            connection_text = error.empty() ? (qemu_connection ? "QEMU disconnected - capture retained" : "Disconnected") : error;
            lv_label_set_text(connection_status, connection_text.c_str());
            follow_latest();
            refresh();
        } else if (worker.joinable()) {
            const std::string status = stop ? "Disconnecting..." : connected ?
                (model.has_header() ? (qemu_connection ? "Receiving QEMU trace" : "Receiving trace") : "Awaiting trace (@ETR)") : "Connecting...";
            if (status != connection_text) { connection_text = status; lv_label_set_text(connection_status, status.c_str()); }
        }
        const auto now = std::chrono::steady_clock::now();
        if ((data_dirty || lost != displayed_dropped_bytes) && now >= refresh_due) {
            // The axis, labels and analyzed spans share one visible range.
            // Update bounds only when rebuilding that displayed snapshot.
            follow_latest();
            refresh(); displayed_dropped_bytes = lost; refresh_due = now + std::chrono::milliseconds(200);
        }
    }
    void follow_latest() {
        if (!lv_obj_has_state(follow, LV_STATE_CHECKED)) return;
        if (auto_fit) fit();
        else if (!stop && model.last_timestamp() > end) {
            const auto width = end - begin; end = model.last_timestamp(); begin = end > width ? end - width : 0;
        }
    }
    void fit() {
        begin = model.first_timestamp(); end = model.last_timestamp();
        if (end <= begin) { if (begin) --begin; else end = 1; }
        auto_fit = true; has_selection = false;
    }
    void zoom(double factor) {
        if (model.events().empty()) return;
        const auto full_begin = model.first_timestamp(), full_end = model.last_timestamp();
        const auto total = std::max<std::uint64_t>(1, full_end - full_begin);
        const auto width = std::max<std::uint64_t>(1, std::min<std::uint64_t>(total, static_cast<std::uint64_t>((end - begin) * factor)));
        const auto middle = begin + (end - begin) / 2;
        begin = middle > width / 2 ? middle - width / 2 : 0;
        if (begin < full_begin) begin = full_begin;
        const auto latest_begin = full_end >= width ? full_end - width : full_begin;
        if (begin > latest_begin) begin = latest_begin;
        end = begin + width; auto_fit = false; has_selection = false; refresh();
    }
    void pan(int direction) {
        const auto width = end - begin, step = std::max<std::uint64_t>(1, width / 3);
        const auto first = model.first_timestamp(), last = model.last_timestamp();
        if (last <= first) return;
        if (direction < 0) begin = begin > first + step ? begin - step : first;
        else if (last > width) begin = std::min(begin + std::min(step, last - begin), last - width);
        end = begin + width; auto_fit = false; has_selection = false; refresh();
    }
    bool load(const std::filesystem::path& file) {
        if (worker.joinable()) { lv_label_set_text(inspector, "Disconnect live capture before opening a file, and wait for it to close."); return false; }
        std::string error;
        if (!model.load(file, error)) { lv_label_set_text(inspector, error.c_str()); return false; }
        lv_textarea_set_text(path, file.u8string().c_str()); selected_task = 0; fit(); refresh();
        lv_label_set_text(inspector, "Loaded capture. Drag the timeline to measure an interval."); return true;
    }
    void open() {
        auto typed = std::filesystem::u8path(lv_textarea_get_text(path));
#ifdef _WIN32
        const auto file = choose_file(false, typed); if (!file.empty()) load(file);
#else
        if (!typed.empty()) load(typed); else lv_label_set_text(inspector, "Enter a trace file path, then choose Open.");
#endif
    }
    void save() {
        if (!model.has_header()) { lv_label_set_text(inspector, "Load or capture trace events before saving."); return; }
        auto file = std::filesystem::u8path(lv_textarea_get_text(path));
#ifdef _WIN32
        file = choose_file(true, file.empty() ? std::filesystem::path("capture.etrace") : file);
#else
        if (file.empty()) { lv_label_set_text(inspector, "Enter an output file path, then choose Save."); return; }
#endif
        if (file.empty()) return;
        std::string error;
        if (model.save(file, error)) { lv_textarea_set_text(path, file.u8string().c_str()); lv_label_set_text(inspector, "Trace saved."); }
        else lv_label_set_text(inspector, error.c_str());
    }
    void demo() {
        if (worker.joinable()) { lv_label_set_text(inspector, "Disconnect live capture before loading the demo, and wait for it to close."); return; }
        model.clear(); model.feed(demo_trace()); model.finish(); selected_task = 0; fit(); refresh();
        lv_label_set_text(inspector, "Demo capture - simulated tasks, not a connected device.");
        lv_textarea_set_text(path, "");
    }
    void refresh() {
        data_dirty = false;
        analysis = model.analyze(begin, end);
        std::ostringstream description;
        if (model.has_header()) {
            description << "Session " << model.header().session << "  |  " << model.events().size() << " retained events  |  " << model.tasks().size() << " tasks  |  1 us timestamps";
            for (const auto& core : analysis.cores)
                description << "  |  CPU" << core.core << " " << percentage(core.busy_percent_of_known) << " busy (" << percentage(core.known_percent) << " known)";
        } else description << "Open a capture, load the demo, or connect to a tracing-enabled ESP-OS device.";
        lv_label_set_text(summary, description.str().c_str());
        std::string choices = "All tasks"; std::vector<std::uint64_t> keys{0}; unsigned selected = 0;
        for (const auto& task : model.tasks()) {
            choices += '\n' + display_text(task.name) + " [" + std::to_string(task.object_id) + "]";
            keys.push_back(task.key); if (task.key == selected_task) selected = static_cast<unsigned>(keys.size()-1);
        }
        filter_keys = std::move(keys);
        if (choices != task_choices) { task_choices = choices; lv_dropdown_set_options(task_filter, choices.c_str()); }
        lv_dropdown_set_selected(task_filter, selected);
        if (!selected) selected_task = 0;
        const auto& d = model.diagnostics();
        std::uint64_t lost; { std::lock_guard<std::mutex> lock(mutex); lost = dropped_bytes; }
        std::ostringstream warnings;
        warnings << "Device overwritten " << d.device_overwritten << "  |  object drops " << d.device_object_drops
                 << "  |  missing events " << d.missing_events << "  |  host evicted " << d.host_evicted
                 << "  |  malformed " << d.malformed_lines << "  |  receive dropped " << lost << " bytes";
        if (d.unsupported_versions) warnings << "  |  unsupported version " << d.unsupported_versions;
        if (d.host_metadata_drops) warnings << "  |  metadata dropped " << d.host_metadata_drops;
        if (analysis.spans.size() > 30000) warnings << "  |  zoom in for full timeline detail";
        lv_label_set_text(diagnostics, warnings.str().c_str());
        lv_obj_set_style_text_color(diagnostics, lv_color_hex(d.device_overwritten || d.device_object_drops || d.missing_events || d.host_evicted || d.host_metadata_drops || d.malformed_lines || lost ? 0xa34b25 : muted), 0);
        lv_label_set_text(window_label, ("Visible range " + milliseconds(begin) + " - " + milliseconds(end) + " ms  |  drag to measure; colours identify tasks, grey is idle, dark gaps are unknown").c_str());
        lanes.clear(); lane_keys.clear();
        for (const auto& span : analysis.spans) {
            const auto* task = model.find_task(span.task_key);
            if (span.known && wanted(task)) lanes.emplace(std::make_pair(span.core, span.task_key), 0);
        }
        const bool any_known = std::any_of(analysis.spans.begin(), analysis.spans.end(), [](const RunSpan& span) { return span.known; });
        if (lanes.empty() && !selected_task && !any_known)
            for (std::uint32_t core = 0; core < std::min<std::uint32_t>(model.header().cores, 8); ++core) lanes.emplace(std::make_pair(core, 0), 0);
        int index = 0;
        for (auto& lane : lanes) { lane.second = index++; lane_keys.push_back(lane.first); }
        lv_obj_set_height(timeline, std::max(250, axis_height + static_cast<int>(lanes.size()) * lane_height + 8));
        lv_obj_invalidate(timeline);
        lv_table_set_row_count(task_table, static_cast<uint32_t>(analysis.tasks.size()+1));
        lv_table_set_cell_value(task_table,0,0,"Task"); lv_table_set_cell_value(task_table,0,1,"CPU ms"); lv_table_set_cell_value(task_table,0,2,"Share");
        auto stats = analysis.tasks; std::sort(stats.begin(),stats.end(),[](const auto& a,const auto& b){return a.runtime_us>b.runtime_us;});
        std::size_t out = 1;
        const auto denominator = static_cast<long double>(end - begin) * std::max<std::uint32_t>(1, model.header().cores);
        for (const auto& task : stats) {
            if (!wanted(model.find_task(task.task_key))) continue;
            lv_table_set_cell_value(task_table,static_cast<uint32_t>(out),0,display_text(task.name).c_str());
            lv_table_set_cell_value(task_table,static_cast<uint32_t>(out),1,milliseconds(task.runtime_us).c_str());
            lv_table_set_cell_value(task_table,static_cast<uint32_t>(out),2,percentage(denominator ? static_cast<double>(100.L*task.runtime_us/denominator):0).c_str()); ++out;
        }
        lv_table_set_row_count(task_table,static_cast<uint32_t>(std::max<std::size_t>(1,out)));
        visible_sequences.clear();
        lv_table_set_row_count(event_table, 1);
        const char* names[] = {"Time ms","CPU","Event","Object","Value / label"};
        for (uint32_t i=0;i<5;++i) lv_table_set_cell_value(event_table,0,i,names[i]);
        for (auto it=model.events().rbegin();it!=model.events().rend() && visible_sequences.size()<100;++it) {
            if (it->timestamp_us<begin || it->timestamp_us>end || !wanted(model.find_task(it->task_key))) continue;
            visible_sequences.push_back(it->sequence); const auto r=static_cast<uint32_t>(visible_sequences.size());
            lv_table_set_cell_value(event_table,r,0,milliseconds(it->timestamp_us).c_str());
            lv_table_set_cell_value(event_table,r,1,std::to_string(it->core).c_str());
            lv_table_set_cell_value(event_table,r,2,event_name(it->type));
            lv_table_set_cell_value(event_table,r,3,std::to_string(it->object_id).c_str());
            auto value=std::to_string(it->value); if(!it->text.empty())value+=" / "+display_text(it->text);
            lv_table_set_cell_value(event_table,r,4,value.c_str());
        }
    }
    void inspect_event() {
        uint32_t r=0,c=0; lv_table_get_selected_cell(event_table,&r,&c); (void)c;
        if (!r || r>visible_sequences.size()) return;
        const auto sequence=visible_sequences[r-1];
        auto it=std::find_if(model.events().begin(),model.events().end(),[&](const auto& e){return e.sequence==sequence;});
        if(it==model.events().end())return;
        const auto* task=model.find_task(it->task_key);
        auto detail="Event #"+std::to_string(it->sequence)+"  "+event_name(it->type)+" at "+milliseconds(it->timestamp_us)+" ms, CPU "+std::to_string(it->core)+", object "+std::to_string(it->object_id)+", related "+std::to_string(it->related_id)+", value "+std::to_string(it->value)+(task?", task "+display_text(task->name):"")+(it->text.empty()?"":", "+display_text(it->text));
        const auto queue_id=it->type==EventType::QueueCreate||it->type==EventType::QueueDelete?it->object_id:it->related_id;
        const auto queue=model.queues().find(queue_id);
        if(queue!=model.queues().end())detail+=", queue "+display_text(queue->second.name);
        lv_label_set_text(inspector,detail.c_str());
    }
    int time_x(std::uint64_t time, int left, int width) const {
        const auto ratio = time <= begin ? 0.L : time >= end ? 1.L : static_cast<long double>(time-begin)/(end-begin);
        return left+static_cast<int>(ratio*width);
    }
    static void rectangle(lv_layer_t* layer,int x1,int y1,int x2,int y2,uint32_t color,lv_opa_t opacity=LV_OPA_COVER) {
        if(x2<x1||y2<y1)return;
        lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_hex(color);d.bg_opa=opacity;d.radius=3;
        const lv_area_t area{x1,y1,x2,y2};lv_draw_rect(layer,&d,&area);
    }
    static void draw_text(lv_layer_t* layer,const std::string& value,int x,int y,int width,uint32_t color) {
        lv_draw_label_dsc_t d;lv_draw_label_dsc_init(&d);d.text=value.c_str();d.text_local=1;d.font=&lv_font_montserrat_14;d.color=lv_color_hex(color);
        const lv_area_t area{x,y,x+width,y+22};lv_draw_label(layer,&d,&area);
    }
    static void draw_event(lv_event_t* event) { static_cast<Impl*>(lv_event_get_user_data(event))->draw(lv_event_get_layer(event)); }
    void draw(lv_layer_t* layer) {
        lv_area_t area,clip;lv_obj_get_content_coords(timeline,&area);lv_obj_get_content_coords(timeline_scroll,&clip);
        const int left=area.x1+label_width,width=std::max(1,area.x2-left-8);
        for(int i=0;i<=5;++i) {
            const int x=left+width*i/5;
            rectangle(layer,x,area.y1+axis_height,x,area.y2,0x304659);
            const auto t=begin+(end-begin)*static_cast<unsigned>(i)/5;
            draw_text(layer,milliseconds(t),std::min(x,area.x2-95),area.y1+6,95,0xc9d8e5);
        }
        for(const auto& entry:lanes) {
            const int y=area.y1+axis_height+entry.second*lane_height;
            if(y+lane_height<clip.y1||y>clip.y2)continue;
            const auto* task=model.find_task(entry.first.second);
            draw_text(layer,"C"+std::to_string(entry.first.first)+"  "+(task?display_text(task->name):"Unknown"),area.x1+8,y+4,label_width-16,0xd8e6f1);
            rectangle(layer,left,y+2,left+width,y+lane_height-3,0x1d3243);
        }
        // Per-lane pixel coverage bounds drawing work without dropping periodic tasks.
        std::vector<int> painted(lanes.size(),left-1);
        for(const auto& span:analysis.spans) {
            if(!span.known||span.end_us<=begin||span.begin_us>=end)continue;
            auto lane=lanes.find({span.core,span.task_key});if(lane==lanes.end())continue;
            const int y=area.y1+axis_height+lane->second*lane_height;
            if(y+lane_height<clip.y1||y>clip.y2)continue;
            int x1=time_x(span.begin_us,left,width);
            const int x2=std::min(left+width,std::max(x1+1,time_x(span.end_us,left,width)-1));
            auto& previous=painted[static_cast<std::size_t>(lane->second)];
            if(x2<=previous)continue;
            x1=std::max(x1,previous+1);previous=x2;
            rectangle(layer,x1,y+3,x2,y+lane_height-4,span.idle?0x738498:task_color(span.task_key));
        }
        for(const auto& loss:analysis.losses) {
            if(loss.timestamp_us<begin||loss.timestamp_us>end)continue;
            const int x=time_x(loss.timestamp_us,left,width);rectangle(layer,x,area.y1+axis_height,x+1,area.y2,0xf28371);
        }
        std::size_t markers=0;
        if(lv_obj_has_state(show_markers,LV_STATE_CHECKED))for(const auto& event:model.events()) {
                if(event.type!=EventType::Marker||event.timestamp_us<begin||event.timestamp_us>end||++markers>500)continue;
                const int x=time_x(event.timestamp_us,left,width);rectangle(layer,x,area.y1+axis_height,x,area.y2,0xf4ce6d);
            }
        if(has_selection) {
            const int x1=time_x(std::min(selection_anchor,selection_end),left,width),x2=time_x(std::max(selection_anchor,selection_end),left,width);
            rectangle(layer,x1,area.y1+axis_height,std::max(x1+1,x2),area.y2,0xadcff4,LV_OPA_20);
        }
        if(!model.has_header())draw_text(layer,"Load a trace or choose Demo to see task execution.",left,area.y1+80,std::max(100,width-20),0xd8e6f1);
        else if(lanes.empty())draw_text(layer,"No matching task runs in this time range.",left,area.y1+80,std::max(100,width-20),0xd8e6f1);
    }
    static void pointer_event(lv_event_t* event) {
        const auto code=lv_event_get_code(event);
        if(code!=LV_EVENT_PRESSED&&code!=LV_EVENT_PRESSING&&code!=LV_EVENT_RELEASED&&code!=LV_EVENT_PRESS_LOST)return;
        auto& s=*static_cast<Impl*>(lv_event_get_user_data(event));
        auto* input=lv_event_get_indev(event);if(!input)return;
        lv_point_t point;lv_indev_get_point(input,&point);
        lv_area_t area;lv_obj_get_content_coords(s.timeline,&area);
        const int left=area.x1+label_width,width=std::max(1,area.x2-left-8);
        const auto offset=std::clamp(point.x-left,0,width);
        const auto t=s.begin+static_cast<std::uint64_t>(static_cast<long double>(s.end-s.begin)*offset/width);
        if(code==LV_EVENT_PRESSED) {
            if(point.x<left||point.y<area.y1+axis_height)return;
            s.auto_fit=false;s.dragging=true;s.has_selection=true;s.selection_anchor=s.selection_end=t;
            lv_obj_remove_state(s.follow,LV_STATE_CHECKED);
        }
        if(s.dragging) {
            s.selection_end=t;
            lv_label_set_text(s.inspector,("Selected interval "+milliseconds(std::min(s.selection_anchor,s.selection_end))+" - "+milliseconds(std::max(s.selection_anchor,s.selection_end))+" ms; duration "+milliseconds(s.selection_anchor>s.selection_end?s.selection_anchor-s.selection_end:s.selection_end-s.selection_anchor)+" ms").c_str());
            lv_obj_invalidate(s.timeline);
        }
        if(code==LV_EVENT_RELEASED||code==LV_EVENT_PRESS_LOST) {
            if(s.dragging&&s.selection_anchor==s.selection_end) {
                const int row=(point.y-area.y1-axis_height)/lane_height;
                if(row>=0&&static_cast<std::size_t>(row)<s.lane_keys.size()) {
                    auto key=s.lane_keys[row];
                    for(const auto& span:s.analysis.spans)if(span.known&&span.core==key.first&&span.task_key==key.second&&span.begin_us<=t&&span.end_us>=t) {
                        auto* task=s.model.find_task(span.task_key);
                        lv_label_set_text(s.inspector,("CPU "+std::to_string(span.core)+"  "+(task?display_text(task->name):"unknown")+"  run "+milliseconds(span.begin_us)+" - "+milliseconds(span.end_us)+" ms ("+milliseconds(span.end_us-span.begin_us)+" ms)").c_str());break;
                    }
                }
            }
            s.dragging=false;
        }
    }
};

TraceViewer::TraceViewer(std::string port,unsigned baud) : impl_(std::make_unique<Impl>(std::move(port),baud)) {}
TraceViewer::~TraceViewer()=default;
bool TraceViewer::load(const std::filesystem::path& path){return impl_->load(path);}
void TraceViewer::demo(){impl_->demo();}
void TraceViewer::poll(){impl_->poll();}
void TraceViewer::connect_qemu(unsigned port){impl_->start_qemu(port);}
void TraceViewer::prefill_qemu_port(unsigned port){
    if(!port||port>65535)throw std::invalid_argument("QEMU port must be from 1 to 65535");
    lv_textarea_set_text(impl_->qemu_port,std::to_string(port).c_str());
}
void TraceViewer::disconnect(){impl_->stop_serial();}
std::string TraceViewer::capture_error() const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->worker_error;}
std::size_t TraceViewer::event_count() const{return impl_->model.events().size();}
void TraceViewer::verify_interactions(){
    if(!impl_->model.has_header())impl_->demo();
    if(impl_->analysis.begin_us!=impl_->begin||impl_->analysis.end_us!=impl_->end)
        throw std::runtime_error("Displayed live bounds differ from analyzed timeline data");
    if(impl_->model.events().empty()||impl_->analysis.spans.empty())throw std::runtime_error("Trace did not produce timeline data");
    // Live input can advance the model between throttled display refreshes.
    // Compare zoom/Fit against a fresh full-capture range, with the model stable
    // on this UI thread throughout the interaction check.
    impl_->fit();impl_->refresh();
    const auto original=impl_->end-impl_->begin;impl_->zoom(0.5);
    if(impl_->end-impl_->begin>=original)throw std::runtime_error("Timeline zoom did not reduce the visible range");
    impl_->fit();impl_->refresh();
    if(impl_->end-impl_->begin!=original)throw std::runtime_error("Timeline Fit did not restore the capture range");
    lv_obj_add_state(impl_->hide_idle,LV_STATE_CHECKED);impl_->refresh();
    for(const auto& lane:impl_->lanes){const auto* task=impl_->model.find_task(lane.first.second);if(task&&task->idle)throw std::runtime_error("Idle filtering left an idle lane visible");}
    lv_obj_remove_state(impl_->hide_idle,LV_STATE_CHECKED);impl_->refresh();
    if(impl_->filter_keys.size()>1){
        lv_dropdown_set_selected(impl_->task_filter,1);
        lv_obj_send_event(impl_->task_filter,LV_EVENT_VALUE_CHANGED,nullptr);
        if(impl_->selected_task!=impl_->filter_keys[1])throw std::runtime_error("Task selector did not update the selected task");
        for(const auto& lane:impl_->lanes)if(lane.first.second!=impl_->selected_task)throw std::runtime_error("Task filtering left an unrelated task visible");
        lv_dropdown_set_selected(impl_->task_filter,0);
        lv_obj_send_event(impl_->task_filter,LV_EVENT_VALUE_CHANGED,nullptr);
    }
}
}

#pragma once

#include "ProjectGenerator.h"
#include "ProjectBuild.h"
#include "QemuRunner.h"
#include "SerialMonitor.h"
#include "SerialMonitorText.h"
#include <lvgl.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include <chrono>
#include <optional>

namespace espos::creator {
class ProjectCreatorUI {
public:
    explicit ProjectCreatorUI(Options options, std::filesystem::path settings_file = {},
                              BuildTools tools = {}, std::string serial_port = {}, unsigned monitor_baud = 115200,
                              std::string ui_format = "c", bool qemu_trace = true,
                              unsigned qemu_trace_port = default_qemu_trace_port);
    ~ProjectCreatorUI();
    void poll();
    void begin_generation();
    void begin_build(bool upload = false, bool emulate = false);
    void verify_interactions();
    void show_monitor();
    void verify_monitor_preview();
    void open_ui_designer();
    void show_ui_designer();
    void show_libraries();
    void show_trace();
    void show_fat_storage();
    bool busy() const { return busy_; }
    bool succeeded() const { return succeeded_; }
    bool finished() const { return finished_; }
    Options options() const;
    void remember() const;
    void cancel_operation() { cancel_ = true; }
    bool output_contains(const std::string& text) const;
    void configure_qemu_viewer(const std::filesystem::path& executable, bool headless,
                               const std::filesystem::path& input_script = {}, const std::filesystem::path& screenshot = {});
private:
    void build();
    void update_preview();
    void build_fat_storage();
    void update_fat_storage();
    void verify_fat_storage_interactions();
    void set_fat_values(const Options& value);
    void set_editable(bool editable);
    void choose_folder(lv_obj_t* target);
    void refresh_folders();
    void close_folder_picker();
    void refresh_ports();
    void update_actions();
    std::string selected_port() const;
    void open_tools();
    void poll_build();
    void connect_monitor();
    void start_monitor(const SerialMonitorOptions& settings, bool after_upload = false);
    void disconnect_monitor(const std::string& reason = "Disconnected");
    void poll_monitor();
    unsigned selected_baud() const;
    unsigned selected_qemu_trace_port() const;
    void update_monitor_actions();
    void poll_ui_designer();
    static void designer_clicked(lv_event_t* event);
    static void designer_apply_clicked(lv_event_t* event);
    static void designer_format_changed(lv_event_t* event);
    static void changed(lv_event_t* event);
    static void fat_enabled_changed(lv_event_t* event);
    static void fat_load_clicked(lv_event_t* event);
    static void browse_fat_content(lv_event_t* event);
    static void libraries_clicked(lv_event_t* event);
    static void trace_open_clicked(lv_event_t* event);
    static void generate_clicked(lv_event_t* event);
    static void browse_source(lv_event_t* event);
    static void browse_output(lv_event_t* event);
    static void folder_action(lv_event_t* event);
    static void folder_selected(lv_event_t* event);
    static void textarea_focus(lv_event_t* event);
    static void build_clicked(lv_event_t* event);
    static void upload_clicked(lv_event_t* event);
    static void qemu_clicked(lv_event_t* event);
    static void cancel_clicked(lv_event_t* event);
    static void ports_refresh_clicked(lv_event_t* event);
    static void port_changed(lv_event_t* event);
    static void tools_clicked(lv_event_t* event);
    static void tools_action(lv_event_t* event);
    static void monitor_connect_clicked(lv_event_t* event);
    static void monitor_disconnect_clicked(lv_event_t* event);
    static void monitor_clear_clicked(lv_event_t* event);
    static void monitor_baud_changed(lv_event_t* event);

    Options initial_;
    std::filesystem::path settings_file_;
    std::vector<lv_obj_t*> controls_;
    lv_obj_t *name_{}, *source_{}, *output_{}, *board_{}, *profile_{}, *wifi_{}, *lvgl_{}, *platformio_{};
    lv_obj_t *core_mqtt_{}, *core_mqtt_agent_{}, *core_sntp_{}, *core_json_{}, *core_pkcs11_{};
    lv_obj_t *task_scheduler_{}, *grasp_{}, *vault_{}, *amqp_{}, *coap_{}, *dds_{}, *lwm2m_{}, *websocket_{}, *fat_filesystem_{};
    lv_obj_t* libraries_button_{};
    lv_obj_t *fat_enabled_{}, *fat_backend_{}, *fat_mount_path_{}, *fat_status_{};
    lv_obj_t* fat_load_{};
    lv_obj_t *fat_content_{}, *fat_content_browse_{};
    bool updating_fat_{false};
    lv_obj_t *fat_common_{}, *fat_flash_{}, *fat_sdmmc_{}, *fat_sdmmc_extra_{}, *fat_sdspi_{};
    lv_obj_t *fat_partition_label_{}, *fat_partition_size_{}, *fat_sdmmc_width_{}, *fat_sdmmc_slot_{};
    lv_obj_t *fat_sdmmc_clk_{}, *fat_sdmmc_cmd_{}, *fat_sdmmc_d0_{}, *fat_sdmmc_d1_{}, *fat_sdmmc_d2_{}, *fat_sdmmc_d3_{};
    lv_obj_t *fat_sdspi_host_{}, *fat_sdspi_clk_{}, *fat_sdspi_mosi_{}, *fat_sdspi_miso_{}, *fat_sdspi_cs_{};
    lv_obj_t *trace_enabled_{}, *trace_stream_{}, *trace_buffer_{}, *trace_status_{}, *trace_qemu_{}, *trace_open_{}, *trace_port_{};
    bool preferred_qemu_trace_ = true;
    unsigned preferred_qemu_trace_port_ = default_qemu_trace_port;
    unsigned qemu_trace_port_ = 0;
    std::vector<unsigned> trace_buffer_choices_;
    lv_obj_t* build_files_{};
    lv_obj_t *preview_{}, *hint_{}, *destination_{}, *status_{}, *detail_{}, *bar_{};
    lv_obj_t *generate_{}, *generate_label_{}, *commands_{};
    lv_obj_t *build_button_{}, *upload_button_{}, *cancel_button_{}, *port_dropdown_{}, *port_refresh_button_{};
    lv_obj_t *qemu_button_{}, *qemu_hint_{};
    lv_obj_t *tabs_{}, *log_panel_{}, *log_label_{};
    lv_obj_t *designer_button_{}, *designer_apply_{}, *designer_status_{}, *designer_format_{};
    std::string preferred_ui_format_ = "c";
    std::filesystem::path designer_project_;
    std::filesystem::file_time_type designer_stamp_{};
    std::chrono::steady_clock::time_point designer_poll_{};
    bool designer_received_{false};
    BuildTools tools_;
    std::string preferred_port_;
    std::vector<SerialPort> ports_;
    std::vector<lv_obj_t*> tool_fields_;
    lv_group_t* input_group_{};
    lv_group_t* picker_group_{};
    lv_obj_t *picker_{}, *picker_path_{}, *picker_list_{}, *picker_error_{}, *picker_target_{};
    std::filesystem::path picker_directory_;
    std::vector<std::filesystem::path> picker_entries_;
    std::thread worker_;
    std::atomic_bool cancel_{false};
    mutable std::mutex mutex_;
    Progress progress_;
    Result result_;
    std::string error_;
    bool worker_done_{false};
    bool busy_{false}, succeeded_{false}, finished_{false};
    bool regenerating_{false};
    enum class Action { Generate, Build, Upload, Qemu };
    Action action_{Action::Generate};
    std::string pending_output_, log_text_;
    std::filesystem::path log_path_;
    size_t build_step_{0}, build_steps_{0};
    bool qemu_running_{false};
    std::filesystem::path qemu_viewer_executable_, qemu_input_script_, qemu_screenshot_;
    bool qemu_viewer_headless_{false};
    std::chrono::steady_clock::time_point build_started_;
    lv_obj_t *monitor_baud_{}, *monitor_connect_{}, *monitor_disconnect_{}, *monitor_clear_{};
    lv_obj_t *monitor_status_{}, *monitor_panel_{}, *monitor_label_{}, *monitor_autoscroll_{};
    unsigned preferred_baud_ = 115200;
    std::thread monitor_thread_;
    std::atomic_bool monitor_stop_{true}, monitor_done_{true};
    std::mutex monitor_mutex_;
    std::string monitor_pending_, monitor_error_, monitor_disconnect_reason_, monitor_retry_status_;
    std::string monitor_connection_label_;
    std::optional<SerialMonitorOptions> upload_monitor_options_;
    size_t monitor_dropped_ = 0;
    bool monitor_active_ = false, monitor_connected_ = false;
    bool monitor_announced_ = false;
    SerialMonitorText monitor_text_;
};
}

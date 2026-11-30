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
#include <array>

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
    void show_boot_screen();
    void show_sntp();
    void show_lvgl();
    void show_network_services();
    void show_mqtt();
    void show_services(unsigned page = 0);
    void verify_mqtt_secret_regeneration(unsigned stage);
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
    void build_boot_screen();
    void update_boot_screen();
    void clear_boot_logo_preview();
    void set_boot_values(const Options& value);
    void verify_boot_screen_interactions();
    void build_sntp();
    void update_sntp();
    void set_sntp_values(const Options& value);
    void verify_sntp_interactions();
    void build_lvgl();
    void update_lvgl();
    void set_lvgl_values(const Options& value);
    void read_lvgl_values(Options& value) const;
    void verify_lvgl_interactions();
    void build_network_services();
    void update_network_services();
    void read_network_values(Options& value) const;
    void set_network_values(const Options& value);
    void verify_network_interactions();
    void set_mqtt_values(const Options& value);
    void read_mqtt_values(Options& value) const;
    void update_mqtt();
    void verify_mqtt_interactions();
    void build_services();
    void read_service_values(Options& value) const;
    void set_service_values(const Options& value);
    void update_services();
    void verify_service_interactions();
    static void service_changed(lv_event_t* event);
    static void service_browse(lv_event_t* event);
    static void service_load(lv_event_t* event);
    static void service_clear_private(lv_event_t* event);
    static void services_open_clicked(lv_event_t* event);
    static void network_load_clicked(lv_event_t* event);
    static void mqtt_tls_changed(lv_event_t* event);
    static void browse_mqtt_ca(lv_event_t* event);
    void set_editable(bool editable);
    void choose_folder(lv_obj_t* target, bool files = false);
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
    static void browse_boot_logo(lv_event_t* event);
    static void boot_defaults_clicked(lv_event_t* event);
    static void boot_load_clicked(lv_event_t* event);
    static void boot_open_clicked(lv_event_t* event);
    static void sntp_open_clicked(lv_event_t* event);
    static void sntp_enabled_changed(lv_event_t* event);
    static void sntp_defaults_clicked(lv_event_t* event);
    static void sntp_load_clicked(lv_event_t* event);
    static void lvgl_open_clicked(lv_event_t* event);
    static void lvgl_enabled_changed(lv_event_t* event);
    static void lvgl_board_changed(lv_event_t* event);
    static void lvgl_defaults_clicked(lv_event_t* event);
    static void lvgl_load_clicked(lv_event_t* event);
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
    lv_obj_t *name_{}, *source_{}, *output_{}, *board_{}, *profile_{}, *wifi_{}, *lvgl_{};
    lv_obj_t *lvgl_open_{}, *lvgl_enabled_{}, *lvgl_board_{}, *lvgl_width_{}, *lvgl_height_{};
    lv_obj_t *lvgl_rotation_{}, *lvgl_buffer_lines_{}, *lvgl_double_buffer_{}, *lvgl_draw_buffers_in_psram_{}, *lvgl_psram_mode_{};
    lv_obj_t *lvgl_port_info_{}, *lvgl_memory_info_{}, *lvgl_status_{}, *lvgl_defaults_{};
    bool updating_lvgl_{false};
    lv_obj_t *mqtt_{}, *mqtt_agent_{};
    lv_obj_t *ddns_auto_start_{}, *upnp_auto_start_{}, *ddns_unsigned_{}, *ddns_protocol_{}, *network_status_{};
    std::array<lv_obj_t*, 5> network_texts_{};
    std::array<lv_obj_t*, 6> network_numbers_{};
    bool updating_network_{false};
    lv_obj_t *network_pages_{}, *mqtt_auto_start_{}, *mqtt_tls_{}, *mqtt_sync_time_{}, *mqtt_plaintext_{};
    lv_obj_t *mqtt_password_{}, *mqtt_ca_{}, *mqtt_ca_browse_{}, *mqtt_status_{};
    std::array<lv_obj_t*, 4> mqtt_texts_{};
    std::array<lv_obj_t*, 5> mqtt_numbers_{};
    bool mqtt_password_edited_{false}, mqtt_previous_tls_{true};
    std::array<lv_obj_t*, 7> service_libraries_{};
    std::array<lv_obj_t*, 12> service_booleans_{};
    std::array<lv_obj_t*, 6> service_texts_{};
    std::array<lv_obj_t*, 9> service_numbers_{};
    std::array<lv_obj_t*, 4> service_paths_{}, service_browse_{};
    std::array<lv_obj_t*, 2> service_clear_private_{};
    lv_obj_t *services_tab_{}, *services_status_{}, *service_pages_{};
    lv_obj_t* services_open_{};
    bool updating_services_{false}, http_key_edited_{false}, http_token_edited_{false};
    lv_obj_t *task_scheduler_{}, *grasp_{}, *vault_{}, *amqp_{}, *coap_{}, *dds_{}, *lwm2m_{}, *websocket_{}, *esphome_api_{}, *ddns_{}, *upnp_{}, *fat_filesystem_{};
    lv_obj_t* libraries_button_{};
    lv_obj_t *sntp_{}, *sntp_enabled_{}, *sntp_startup_{}, *sntp_daily_{};
    lv_obj_t *sntp_server_{}, *sntp_timeout_{}, *sntp_status_{}, *sntp_open_{};
    bool updating_sntp_{false};
    lv_obj_t *boot_title_{}, *boot_logo_{}, *boot_logo_browse_{}, *boot_failure_{}, *boot_status_{}, *boot_open_{};
    lv_obj_t *boot_preview_{}, *boot_preview_logo_{}, *boot_preview_title_{}, *boot_preview_caption_{};
    lv_obj_t *boot_preview_status_{}, *boot_preview_bar_{}, *boot_preview_percent_{};
    std::array<lv_obj_t*, 7> boot_colors_{}, boot_swatches_{};
    std::string boot_logo_source_;
    std::filesystem::file_time_type boot_logo_stamp_{};
    std::vector<std::uint8_t> boot_logo_bytes_;
    lv_image_dsc_t boot_logo_image_{};
    lv_draw_buf_t* boot_logo_buffer_{};
    bool boot_logo_failed_{false};
    bool updating_boot_{false};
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
    lv_obj_t *overview_target_{}, *overview_features_{};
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
    bool picker_files_{false};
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

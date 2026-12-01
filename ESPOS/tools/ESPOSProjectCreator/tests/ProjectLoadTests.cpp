#include "ProjectGenerator.h"
#include "HostProcess.h"
#include "FatConfiguration.h"
#include "BootScreenConfiguration.h"
#include "SntpConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include "LvglConfiguration.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc); file << text;
    check(file.good(), "Cannot write project-load fixture");
}
std::string get(const fs::path& path) {
    std::ifstream file(path, std::ios::binary); check(file.good(), "Cannot read project-load fixture");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
std::map<fs::path, std::string> snapshot(const fs::path& directory) {
    std::map<fs::path, std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(directory))
        if (entry.is_regular_file()) files.emplace(entry.path().lexically_relative(directory), get(entry.path()));
    return files;
}
struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-project-load-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Options options;
    Fixture() {
        check(fs::create_directory(root), "Fixture must be new");
        options.source_root = root / "source";
        options.output_parent = root / fs::u8path("output spaces \xc3\xa9");
        options.project_name = "loaded-project"; options.board = Board::GenericC3; options.grasp = false;
        fs::create_directory(options.source_root); fs::create_directory(options.output_parent);
        fs::create_directory(options.source_root / "components");
        put(options.source_root / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.22)\nproject(ESPOS)\n");
        for (const auto* file : {"partitions.crowpanel.csv", "partitions.ngram.csv", "sdkconfig.crowpanel.defaults",
                "sdkconfig.freertos-minimal.defaults", "sdkconfig.keyboard-languages.defaults", "sdkconfig.ngram.defaults",
                "sdkconfig.ngram-psram.defaults", "main/CMakeLists.txt", "main/minimal.cpp", "main/main.cpp",
                "Keyboard/CMakeLists.txt", "Keyboards/README.md", "examples/README.md", "components/cron_scheduler/CMakeLists.txt",
                "tools/python/espos_config.py", "tools/python/requirements.txt", "tools/python/pack_ngram_partition.py",
                "tools/python/build_ngtr_index.py", "tools/python/fat_storage_targets.json"})
            put(options.source_root / file, "# fixture\n");
        put(options.source_root / "third_party/freertos/CMakeLists.txt", "# fixture kernel\n");
        put(options.source_root / "third_party/freertos/LICENSE", "MIT\n");
        put(options.source_root / "third_party/freertos/UPSTREAM.json", "{\"commit\":\"fixture\",\"files\":[{\"path\":\"CMakeLists.txt\"},{\"path\":\"LICENSE\"}]}\n");
        generate(options);
    }
    ~Fixture() {
        try { if (fs::weakly_canonical(root).parent_path() == parent && root.filename().u8string().rfind(".espos-project-load-", 0) == 0) fs::remove_all(root); } catch (...) {}
    }
    fs::path project() const { return options.output_parent / options.project_name; }
};

std::string metadata(const Options& o) {
    std::string result = "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"build_system\":\"esp-idf\",\"name\":\"" + o.project_name +
        "\",\"target\":\"" + target_info(o.board).id + "\",\"profile\":\"" + (o.profile == Profile::Full ? "full" : "minimal") +
        "\",\"wifi\":" + (o.wifi ? "true" : "false") + ",\"lvgl\":" + (o.lvgl ? "true" : "false");
    const std::pair<const char*, bool Options::*> flags[] = {
        {"grasp", &Options::grasp}, {"vault", &Options::vault}, {"amqp", &Options::amqp}, {"coap", &Options::coap},
        {"dds", &Options::dds}, {"lwm2m", &Options::lwm2m}, {"websocket", &Options::websocket}, {"esphome_api", &Options::esphome_api},
        {"task_scheduler", &Options::task_scheduler}, {"fat_filesystem", &Options::fat_filesystem},
        {"mqtt", &Options::mqtt}, {"mqtt_agent", &Options::mqtt_agent}, {"ddns", &Options::ddns}, {"upnp", &Options::upnp},
        {"sntp", &Options::sntp}, {"trace_enabled", &Options::trace_enabled}, {"trace_stream", &Options::trace_stream},
        {"ota_manager", &Options::ota_manager}, {"runtime_settings", &Options::runtime_settings}, {"diagnostics", &Options::diagnostics},
        {"app_state", &Options::app_state}, {"mdns_service", &Options::mdns_service}, {"http_service", &Options::http_service}, {"mqtt_outbox", &Options::mqtt_outbox}
    };
    for (const auto& flag : flags) result += std::string(",\"") + flag.first + "\":" + (o.*flag.second ? "true" : "false");
    return result + ",\"trace_buffer_events\":" + std::to_string(o.trace_buffer_events) + detail::fat_metadata(o) +
        detail::boot_metadata(o) + detail::sntp_metadata(o) + detail::network_services_metadata(o) +
        detail::mqtt_metadata(o) + detail::service_metadata(o) + detail::lvgl_metadata(o) + "}\n";
}

void test_roundtrip_and_rejection() {
    Fixture f;
    auto saved = f.options;
    saved.board = Board::GenericS3; saved.profile = Profile::Full; saved.wifi = saved.lvgl = true;
    saved.lvgl_board = "custom"; saved.lvgl_width = 800; saved.lvgl_height = 480; saved.lvgl_rotation = 90;
    saved.lvgl_draw_buffers_in_psram = saved.lvgl_double_buffer = true; saved.lvgl_buffer_lines = 24;
    saved.grasp = saved.task_scheduler = saved.vault = saved.amqp = saved.coap = saved.dds = true;
    saved.lwm2m = saved.websocket = saved.esphome_api = saved.diagnostics = true;
    saved.boot_title = "Loaded ESP-OS"; saved.boot_background_color = "#123456";
    saved.sntp = true; saved.sntp_server = "time.example.org"; saved.sntp_daily_sync = false;
    saved.trace_enabled = saved.trace_stream = true; saved.trace_buffer_events = 768;
    saved.fat_filesystem = true; saved.fat_mount_path = "/data"; saved.fat_partition_size_kib = 1024;
    saved.mqtt = true; saved.mqtt_auto_start = false; saved.mqtt_tls = false;
    saved.mqtt_broker = "broker.example.org"; saved.mqtt_client_id = "loaded-client";
    saved.mqtt_username = "private-user"; saved.mqtt_allow_plaintext_credentials = true;
    saved.mqtt_password = "fixture-password-do-not-log"; saved.mqtt_password_provided = true;
    put(f.project() / detail::mqtt_secret_path, saved.mqtt_password);
    const auto document = metadata(saved);
    put(f.project() / "project.json", document);
    put(f.project() / "main/custom.cpp", "// application must be preserved\n");
    put(f.project() / ".creator/qemu/running.marker", "running emulator state\n");
    const auto before = snapshot(f.project());
    Options defaults; defaults.source_root = f.options.source_root; defaults.project_name = "unrelated";
    defaults.ddns = defaults.upnp = defaults.mqtt_agent = defaults.http_service = true;
    const auto loaded = load_project_options(f.project(), defaults);
    check(loaded.source_root == defaults.source_root && loaded.project_name == saved.project_name &&
        loaded.output_parent == fs::canonical(saved.output_parent), "Project location/source selection lost");
    check(metadata(loaded) == document, "Saved project configuration did not round-trip");
    check(loaded.mqtt_password == saved.mqtt_password && !loaded.mqtt_password_provided,
        "Private MQTT password must load without becoming a replacement input");
    check(defaults.project_name == "unrelated" && defaults.ddns, "Loader changed input defaults");
    check(snapshot(f.project()) == before, "Read-only load changed project, application, credentials or QEMU files");
    const auto reject = [&](std::string text) {
        put(f.project() / "project.json", text);
        const auto unchanged = snapshot(f.project());
        bool rejected = false;
        try { (void)load_project_options(f.project(), defaults); } catch (const std::exception&) { rejected = true; }
        check(rejected, "Malformed project must be rejected");
        check(snapshot(f.project()) == unchanged, "Rejected load changed project files");
    };
    const auto replace = [&](const std::string& old, const std::string& value) {
        auto text = document; const auto at = text.find(old); check(at != std::string::npos, "Missing test metadata field");
        text.replace(at, old.size(), value); reject(text);
    };
    reject("{\"format\":1,\"format\":1}\n");
    replace("\"generator\":\"ESPOS Project Creator\"", "\"generator\":\"foreign\"");
    replace("\"target\":\"esp32s3\"", "\"target\":\"unknown\"");
    replace("\"profile\":\"full\"", "\"profile\":\"unknown\"");
    replace("\"name\":\"loaded-project\"", "\"name\":\"another-project\"");
    replace("\"wifi\":true", "\"wifi\":\"true\"");
    replace("\"coap\":true", "\"coap\":3");
    replace("\"trace_buffer_events\":768", "\"trace_buffer_events\":9000");
    replace("\"lvgl_width\": 800", "\"lvgl_width\": 1");
    replace(detail::mqtt_secret_path, "../outside-password");
    put(f.project() / "project.json", document);
    fs::remove(f.project() / detail::mqtt_secret_path);
    reject(document);
    put(f.project() / detail::mqtt_secret_path, saved.mqtt_password);
    fs::remove(f.project() / "CMakePresets.json");
    reject(document);
}

void test_cli(const fs::path& application) {
    Fixture f;
    const auto invoke = [&](std::vector<std::string> arguments) {
        Command command; command.executable = application; command.working_directory = f.root;
        command.arguments = {"--source", f.options.source_root.u8string(), "--no-settings"};
        command.arguments.insert(command.arguments.end(), arguments.begin(), arguments.end());
        std::string output; const auto result = run_process(command, [&](const std::string& chunk) { output += chunk; });
        if (result.exit_code != 0) throw std::runtime_error("CLI project-load regression failed: " + output);
    };
    invoke({"--load-project", f.project().u8string(), "--regenerate"});
    auto loaded = load_project_options(f.project());
    check(loaded.board == Board::GenericC3 && !loaded.grasp, "CLI regeneration reset saved project selections");
    invoke({"--target", "esp32s3", "--load-project", f.project().u8string(), "--regenerate"});
    check(load_project_options(f.project()).board == Board::GenericS3, "Explicit option before load was lost");
    invoke({"--load-project", f.project().u8string(), "--target", "esp32c3", "--regenerate"});
    check(load_project_options(f.project()).board == Board::GenericC3, "Explicit option after load was lost");
    const auto before = snapshot(f.project());
    for (const auto* page : {"--show-libraries", "--show-ui-designer", "--show-trace", "--show-monitor", "--show-lvgl"})
        invoke({"--load-project", f.project().u8string(), "--headless", page});
    check(snapshot(f.project()) == before, "Opening a selected project's GUI page mutated it");
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--cli") test_cli(fs::absolute(fs::u8path(argv[2])));
        else test_roundtrip_and_rejection();
        std::cout << "Project loading checks passed.\n"; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

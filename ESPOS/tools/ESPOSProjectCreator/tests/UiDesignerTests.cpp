#include "UiDesigner.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path()); std::ofstream(path, std::ios::binary) << text;
}
struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-designer-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Options options;
    fs::path project;
    Fixture() {
        fs::create_directory(root);
        options.source_root = root / "source";
        options.output_parent = root / "projects";
        options.project_name = "editor-project";
        fs::create_directory(options.output_parent);
        for (const auto* file : {"CMakeLists.txt", "main/CMakeLists.txt", "main/minimal.cpp", "third_party/freertos/CMakeLists.txt",
                 "components/cron_scheduler/CMakeLists.txt", "components/grasp/CMakeLists.txt"})
            put(options.source_root / file, "# fixture\n");
        project = options.output_parent / options.project_name;
        put(project / "project.json", R"({"format":1,"generator":"ESPOS Project Creator","name":"editor-project","target":"esp32s3","profile":"minimal","wifi":false,"lvgl":false,"platformio":false})");
        put(project / "espos.yaml", "espos:\n  name: editor-project\n  profile: minimal\nwifi:\n  enabled: false\nlvgl:\n  enabled: false\ni2c: []\ndrivers: []\n");
        put(project / "CMakeLists.txt", "# project\n");
        put(project / "CMakePresets.json", "{}\n");
        put(ui_designer_executable(options.source_root), "fixture\n");
    }
    ~Fixture() { try { if (fs::weakly_canonical(root).parent_path() == parent && root.filename().u8string().rfind(".espos-designer-tests-", 0) == 0) fs::remove_all(root); } catch (...) {} }
};
void test_project_context_and_design_reopen() {
    Fixture fixture;
    auto command = plan_ui_designer(fixture.options);
    check(command.arguments == std::vector<std::string>{"--espos-project", fixture.project.u8string(), "--espos-format", "c"}, "Designer must receive the selected firmware project and integration format");
    check(command.environment.at("UICREATOR_SESSION_DIR") == (fixture.project / ".creator/ui/session").u8string(), "Designer must isolate project session data");
    check(command.working_directory == command.executable.parent_path(), "Designer assets need the bundled runtime directory");
    check(!project_has_designed_ui(fixture.project), "An empty project cannot report a returned UI");
    for (const auto* file : {"espos-ui.json", "ui.h", "ui.c", "CMakeLists.txt", "project.json"}) put(fixture.project / "components/GeneratedUI" / file, "{}\n");
    check(project_has_designed_ui(fixture.project), "Returned UI was not detected");
    check(designed_ui_needs_regeneration(fixture.project), "A new UI must require its build settings applied");
    mark_designed_ui_applied(fixture.project);
    check(!designed_ui_needs_regeneration(fixture.project), "Applied UI revision was not remembered");
    put(fixture.project / "components/GeneratedUI/espos-ui.json", "{\"revision\":2}\n");
    check(designed_ui_needs_regeneration(fixture.project), "A changed UI must require regeneration");
    check(plan_ui_designer(fixture.options, "protobuf").arguments[3] == "protobuf", "Protobuf selection was not passed to the designer");
    command = plan_ui_designer(fixture.options);
    check(command.arguments.back() == (fixture.project / "components/GeneratedUI/project.json").u8string(), "Designer must reopen the editable returned design");
    fs::remove(ui_designer_executable(fixture.options.source_root));
    bool failed = false;
    try { plan_ui_designer(fixture.options); } catch (const std::exception&) { failed = true; }
    check(failed, "A missing designer runtime must report an error");
}
}
int main() {
    try { test_project_context_and_design_reopen(); std::cout << "UI Designer project binding, session isolation and editable design reopening tests passed\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

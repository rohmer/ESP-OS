#include "QemuRunner.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void put(const fs::path& path) { fs::create_directories(path.parent_path()); std::ofstream(path) << "fixture\n"; }
struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-qemu-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path bundle = root / "bundle with spaces";
    BuildRequest request;
    Fixture() {
        check(fs::create_directory(root), "Fixture must be new");
        request.project_directory = root / "project with spaces";
        request.options.board = Board::GenericS3;
#ifdef _WIN32
        request.tools.idf_python = root / "python/python.exe";
        put(bundle / "windows-x64/qemu/bin/qemu-system-xtensa.exe");
#elif defined(__APPLE__) && defined(__aarch64__)
        request.tools.idf_python = root / "python/python";
        put(bundle / "macos-arm64/qemu/bin/qemu-system-xtensa");
#elif defined(__APPLE__)
        request.tools.idf_python = root / "python/python";
        put(bundle / "macos-x64/qemu/bin/qemu-system-xtensa");
#elif defined(__aarch64__)
        request.tools.idf_python = root / "python/python";
        put(bundle / "linux-arm64/qemu/bin/qemu-system-xtensa");
#else
        request.tools.idf_python = root / "python/python";
        put(bundle / "linux-x64/qemu/bin/qemu-system-xtensa");
#endif
        put(bundle / "run.py");
        put(request.tools.idf_python);
        fs::create_directory(request.project_directory);
    }
    ~Fixture() {
        try { if (fs::weakly_canonical(root).parent_path() == parent && root.filename().u8string().rfind(".espos-qemu-tests-", 0) == 0) fs::remove_all(root); } catch (...) {}
    }
};
void test_native_and_platformio() {
    Fixture fixture;
    check(validate_qemu(fixture.request, fixture.bundle).empty(), "Native emulator fixture should validate");
    for (const bool platformio : {false, true}) {
        fixture.request.options.platformio = platformio;
        const auto command = plan_qemu(fixture.request, fixture.bundle);
        check(command.executable == fixture.request.tools.idf_python, "QEMU runner used the wrong Python");
        check(command.arguments == std::vector<std::string>{(fixture.bundle / "run.py").u8string(), "--project", fixture.request.project_directory.u8string(),
              "--backend", platformio ? "platformio" : "native", "--target", "esp32s3"}, "QEMU command does not preserve explicit argv/backend/target");
        check(command.working_directory == fixture.request.project_directory, "QEMU command used the wrong project");
        check(command.environment.at("PYTHONUNBUFFERED") == "1", "Virtual UART output must stream without Python buffering");
        check(std::find(command.arguments.begin(), command.arguments.end(), "--port") == command.arguments.end(), "QEMU must not use a physical serial port");
    }
    fixture.request.tools.idf_python.clear();
#ifdef _WIN32
    fixture.request.tools.platformio_executable = fixture.root / "pio/Scripts/platformio.exe";
    put(fixture.root / "pio/Scripts/python.exe");
#else
    fixture.request.tools.platformio_executable = fixture.root / "pio/bin/pio";
    put(fixture.root / "pio/bin/python");
#endif
    check(validate_qemu(fixture.request, fixture.bundle).empty(), "PlatformIO's sibling Python should work");
}
void test_rejections() {
    Fixture fixture;
    fixture.request.options.board = Board::CrowPanelP4;
    check(validate_qemu(fixture.request, fixture.bundle).find("ESP32-P4") != std::string::npos, "Unsupported P4 emulation needs a clear message");
    bool failed = false;
    try { plan_qemu(fixture.request, fixture.bundle); } catch (const std::invalid_argument&) { failed = true; }
    check(failed, "P4 must not silently run as S3");
    fixture.request.options.board = Board::GenericS3;
    fixture.request.tools.idf_python.clear();
    check(!validate_qemu(fixture.request, fixture.bundle).empty(), "Missing Python should be reported");
    fixture.request.tools.idf_python = fixture.root / "python/missing";
    check(!validate_qemu(fixture.request, fixture.root / "missing-bundle").empty(), "Missing runtime should be reported");
}

void test_live_trace_routing() {
    Fixture fixture;
    fixture.request.options.trace_enabled = true;
    auto command = plan_qemu(fixture.request, fixture.bundle);
    const auto has = [&](const char* flag) { return std::find(command.arguments.begin(),command.arguments.end(),flag) != command.arguments.end(); };
    check(has("--trace-port"), "Enabled tracing must expose a local live relay even without automatic viewer launch");
    auto port = std::find(command.arguments.begin(),command.arguments.end(),"--trace-port");
    check(port + 1 != command.arguments.end() && *(port + 1) == "45678", "QEMU must use the fixed default trace port");
    const auto trace_viewer = fixture.root / "trace with spaces/ESPOSTrace";
    put(trace_viewer);
    command = plan_qemu(fixture.request,fixture.bundle,{},true,{},{},trace_viewer);
    check(has("--trace-viewer") && has("--trace-viewer-headless"), "Live viewer argv was not added");
    check(std::find(command.arguments.begin(),command.arguments.end(),fs::absolute(trace_viewer).u8string()) != command.arguments.end(), "Live viewer path was not preserved as one argument");
    command = plan_qemu(fixture.request,fixture.bundle,{},false,{},{},trace_viewer,45679);
    port = std::find(command.arguments.begin(),command.arguments.end(),"--trace-port");
    check(port != command.arguments.end() && port + 1 != command.arguments.end() && *(port + 1) == "45679", "Custom trace port was not passed to the runner that launches the viewer");
    for (const unsigned invalid : {0u,65536u}) {
        bool rejected = false;
        try { plan_qemu(fixture.request,fixture.bundle,{},false,{},{},trace_viewer,invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Invalid trace port must be rejected before launch");
    }
    fixture.request.options.trace_enabled = false;
    command = plan_qemu(fixture.request,fixture.bundle,{},false,{},{},trace_viewer);
    check(!has("--trace-port") && !has("--trace-viewer"), "Disabled tracing must not open a relay or viewer");
}
}
int main() {
    try {
        test_native_and_platformio();
        test_rejections();
        test_live_trace_routing();
        std::cout << "QEMU target, native/PlatformIO command routing, and interpreter tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

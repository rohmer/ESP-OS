#include "QemuRunner.h"

#include <stdexcept>

namespace espos::creator {
namespace {
bool file(const fs::path& path) {
    std::error_code error;
    return !path.empty() && fs::is_regular_file(path, error);
}
fs::path python(const BuildRequest& request) {
    if (file(request.tools.idf_python)) return request.tools.idf_python;
    const auto directory = request.tools.platformio_executable.parent_path();
    if (!directory.empty()) {
        for (const auto* name : {"python.exe", "python", "python3"}) {
            const auto candidate = directory / name;
            if (file(candidate)) return candidate;
        }
    }
    return {};
}
fs::path runtime(const fs::path& root) {
#if defined(_WIN32)
    return root / "windows-x64/qemu/bin/qemu-system-xtensa.exe";
#elif defined(__APPLE__) && defined(__aarch64__)
    return root / "macos-arm64/qemu/bin/qemu-system-xtensa";
#elif defined(__APPLE__)
    return root / "macos-x64/qemu/bin/qemu-system-xtensa";
#elif defined(__aarch64__)
    return root / "linux-arm64/qemu/bin/qemu-system-xtensa";
#else
    return root / "linux-x64/qemu/bin/qemu-system-xtensa";
#endif
}
}

std::string validate_qemu(const BuildRequest& request, const fs::path& bundle_root) {
    if (request.options.board != Board::GenericS3)
        return "QEMU upload currently supports ESP32-S3. Selected target: " + std::string(target_info(request.options.board).label) + ".";
    if (!file(bundle_root / "run.py") || !file(runtime(bundle_root)))
        return "The bundled QEMU runtime is missing for this host. Run tools/qemu/install.py in the ESPOS source tree.";
    if (python(request).empty())
        return "Select an ESP-IDF Python executable in Tools, or a PlatformIO executable beside its Python interpreter.";
    return {};
}

std::vector<Command> plan_qemu_build(const BuildRequest& request, const fs::path& bundle_root) {
    if (const auto error = validate_qemu(request, bundle_root); !error.empty()) throw std::invalid_argument(error);
    if (request.upload) throw std::invalid_argument("QEMU builds cannot upload to a physical serial port.");
    auto commands = plan_build(request);
    const auto state = fs::absolute(request.project_directory / ".creator/qemu");
    Command prepare;
    prepare.executable = fs::absolute(python(request));
    prepare.working_directory = fs::absolute(request.project_directory);
    prepare.arguments = {fs::absolute(bundle_root / "prepare.py").u8string(), "--project",
        prepare.working_directory.u8string(), "--source", fs::absolute(request.options.source_root).u8string(),
        "--backend", request.options.platformio ? "platformio" : "native"};
    prepare.environment["PYTHONUNBUFFERED"] = "1";
    prepare.environment["PYTHONUTF8"] = "1";
    if (request.options.trace_enabled) prepare.arguments.push_back("--live-trace");
    if (request.options.platformio) {
        commands.front().arguments = {"run", "--project-conf", (state / "platformio.ini").u8string(),
            "-e", "espos-qemu", "--jobs", "4"};
        commands.insert(commands.begin(), std::move(prepare));
    } else {
        auto& configure = commands.at(1);
        configure.arguments.insert(configure.arguments.end(), {"-B", (state / "build-native").u8string(),
            "-DESPOS_QEMU_DISPLAY=ON", "-DESPOS_CONFIG=" + (state / "config.yaml").generic_u8string(),
            "-DSDKCONFIG=" + (state / "sdkconfig-native").generic_u8string(),
            "-DSDKCONFIG_DEFAULTS=" + (state / "sdkconfig.defaults").generic_u8string()});
        commands.at(2).arguments = {"--build", (state / "build-native").u8string(), "--parallel", "4"};
        commands.insert(commands.begin() + 1, std::move(prepare));
    }
    return commands;
}

Command plan_qemu(const BuildRequest& request, const fs::path& bundle_root,
                  const fs::path& viewer_executable, bool viewer_headless,
                  const fs::path& input_script, const fs::path& screenshot,
                  const fs::path& trace_viewer_executable, unsigned trace_port) {
    if (const auto error = validate_qemu(request, bundle_root); !error.empty()) throw std::invalid_argument(error);
    Command command;
    command.executable = fs::absolute(python(request));
    command.arguments = {fs::absolute(bundle_root / "run.py").u8string(), "--project",
        fs::absolute(request.project_directory).u8string(), "--backend",
        request.options.platformio ? "platformio" : "native", "--target", "esp32s3"};
    command.working_directory = fs::absolute(request.project_directory);
    command.environment["PYTHONUNBUFFERED"] = "1";
    command.environment["PYTHONUTF8"] = "1";
    if (request.options.trace_enabled) {
        if (!trace_port || trace_port > 65535) throw std::invalid_argument("QEMU trace port must be from 1 to 65535.");
        command.arguments.insert(command.arguments.end(), {"--trace-port", std::to_string(trace_port)});
        if (!trace_viewer_executable.empty()) {
            if (!file(trace_viewer_executable)) throw std::invalid_argument("Build ESP-OS Trace before opening live QEMU tracing.");
            command.arguments.insert(command.arguments.end(), {"--trace-viewer", fs::absolute(trace_viewer_executable).u8string()});
            if (viewer_headless) command.arguments.push_back("--trace-viewer-headless");
        }
    }
    if (!viewer_executable.empty()) {
        const auto state = fs::absolute(request.project_directory / ".creator/qemu");
        command.arguments.insert(command.arguments.end(), {"--graphics", "--viewer-executable",
            fs::absolute(viewer_executable).u8string(), "--build-dir",
            (state / (request.options.platformio ? "pio-build/espos-qemu" : "build-native")).u8string(),
            "--sdkconfig", (state / (request.options.platformio ? "sdkconfig-platformio" : "sdkconfig-native")).u8string()});
        if (viewer_headless) command.arguments.push_back("--viewer-headless");
        if (!input_script.empty()) command.arguments.insert(command.arguments.end(), {"--viewer-input-script", input_script.u8string()});
        if (!screenshot.empty()) command.arguments.insert(command.arguments.end(), {"--viewer-screenshot", screenshot.u8string()});
    }
    return command;
}
}

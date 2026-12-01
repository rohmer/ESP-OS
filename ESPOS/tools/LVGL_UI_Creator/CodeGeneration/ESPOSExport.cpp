#include "ESPOSExport.h"
#include "CCodeGenerator.h"
#include "ProjectAssets.h"
#include "ESPOSProtobufResources.h"
#include <Serialization/AdvancedKeyboard.h>
#include <Serialization/Base64.h>
#include <Serialization/ProjectScreens.h>
#include <Serialization/ProjectTries.h>
#include <Serialization/Protobuf.h>
#include <lv_advanced_keyboard_prediction.h>
#include <ESPOSAdapterSource.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cerrno>
#elif defined(__APPLE__)
#include <stdio.h>
#include <cerrno>
#endif

namespace ESPOSExport {
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;
constexpr const char* owner = "LVGL UI Creator ESPOS Export";

bool SameComponent(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
    auto left = a.native(), right = b.native();
    std::transform(left.begin(), left.end(), left.begin(), [](wchar_t c){ return std::towlower(c); });
    std::transform(right.begin(), right.end(), right.begin(), [](wchar_t c){ return std::towlower(c); });
    return left == right;
#else
    return a == b;
#endif
}
bool Inside(const fs::path& path, const fs::path& root) {
    auto child = path.begin();
    for (auto parent = root.begin(); parent != root.end(); ++parent, ++child)
        if (child == path.end() || !SameComponent(*child, *parent)) return false;
    return true;
}
bool SamePath(const fs::path& a, const fs::path& b) { return Inside(a,b) && Inside(b,a); }
std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot read " + path.u8string());
    std::string result{std::istreambuf_iterator<char>(input), {}};
    if (input.bad()) throw std::runtime_error("Read failed: " + path.u8string());
    return result;
}
json ReadJson(const fs::path& path) { return json::parse(Read(path)); }
void Write(const fs::path& path, const std::string& value) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << value;
    output.close();
    if (!output) throw std::runtime_error("Cannot write " + path.u8string());
}
void Replace(const fs::path& path, const std::string& value) {
    auto temporary = path;
    temporary += ".uicreator-tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Write(temporary,value);
    try {
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Cannot update the UI startup hook");
#else
        fs::rename(temporary,path);
#endif
    } catch (...) { std::error_code ignored;fs::remove(temporary,ignored);throw; }
}
void CheckedPath(const fs::path& root, const fs::path& relative) {
    if (relative.is_absolute() || relative.has_root_name()) throw std::runtime_error("An absolute export path was refused");
    for (const auto& part : relative) if (part == ".." || part == ".") throw std::runtime_error("An export path traversal was refused");
    const auto path = root / relative;
    const auto resolved = fs::weakly_canonical(path);
    if (!Inside(resolved, root) || !SamePath(resolved, path.lexically_normal()))
        throw std::runtime_error("Export paths cannot redirect: " + path.u8string());
    if (fs::is_symlink(fs::symlink_status(path))) throw std::runtime_error("Export links are refused: " + path.u8string());
}
fs::path ProjectRoot(const fs::path& value) {
    if (value.empty()) throw std::runtime_error("Open this editor from an ESPOS project to send a UI back");
    const auto absolute = fs::absolute(value).lexically_normal();
    const auto root = fs::canonical(absolute);
    if (!SamePath(root, absolute) || fs::is_symlink(fs::symlink_status(absolute)))
        throw std::runtime_error("Select the real ESPOS project directory, not a redirected path");
    for (const auto* name : {"CMakeLists.txt", "espos.yaml"}) {
        CheckedPath(root, name);
        if (!fs::is_regular_file(root / name)) throw std::runtime_error("The target is missing " + std::string(name));
    }
    CheckedPath(root, "project.json");
    const auto metadataPath = root / "project.json";
    if (fs::exists(fs::symlink_status(metadataPath))) {
        // Existing metadata is authoritative. A corrupt or foreign generated
        // project must never be reclassified as a source tree to bypass checks.
        if (!fs::is_regular_file(metadataPath)) throw std::runtime_error("Project metadata must be a regular file");
        const auto metadata = ReadJson(metadataPath);
        if (!metadata.is_object() || metadata.value("format", 0) != 1 ||
            metadata.value("generator", "") != "ESPOS Project Creator" ||
            metadata.value("name", "") != root.filename().u8string())
            throw std::runtime_error("Select a matching project generated by ESPOS Project Creator");
    } else {
        // ESP-OS itself is directly configured from espos.yaml and has no
        // Creator project.json. Accept that source layout without inventing
        // ownership metadata or changing its profile/display configuration.
        for (const auto* name : {"tools/python/espos_config.py", "tools/advanced_keyboard_dependency.cmake",
                "main/CMakeLists.txt", "Keyboard/CMakeLists.txt", "third_party/freertos/CMakeLists.txt"}) {
            CheckedPath(root, name);
            if (!fs::is_regular_file(root / name))
                throw std::runtime_error("Select an ESP-OS source tree or generated project; the source target is missing " + std::string(name));
        }
        if (Read(root / "CMakeLists.txt").find("project(ESPOS)") == std::string::npos)
            throw std::runtime_error("A metadata-free source target must declare the native project(ESPOS)");
    }
    CheckedPath(root, "components/GeneratedUI");
    CheckedPath(root, ".creator/ui");
    return root;
}
std::string Nonce() {
    static std::atomic_uint64_t sequence{0};
    std::ostringstream text;
    text << std::hex << std::chrono::steady_clock::now().time_since_epoch().count() << '-' << sequence++;
    return text.str();
}
void MoveExclusive(const fs::path& source, const fs::path& destination) {
    if (fs::exists(fs::symlink_status(destination))) throw std::runtime_error("The export destination changed; existing files were preserved");
#ifdef _WIN32
    for (unsigned attempt = 0; attempt != 10; ++attempt) {
        if (MoveFileW(source.c_str(), destination.c_str())) return;
        const auto error = GetLastError();
        if (attempt == 9 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION))
            throw std::system_error(static_cast<int>(error), std::system_category(), "Cannot publish the exported UI");
        if (fs::exists(fs::symlink_status(destination))) throw std::runtime_error("The export destination appeared concurrently");
        std::this_thread::sleep_for(std::chrono::milliseconds(25 * (attempt + 1)));
    }
#elif defined(__linux__) && defined(SYS_renameat2)
    if (::syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE))
        throw std::system_error(errno,std::generic_category(),"Cannot publish the exported UI");
#elif defined(__APPLE__)
    if (::renamex_np(source.c_str(),destination.c_str(),RENAME_EXCL))
        throw std::system_error(errno,std::generic_category(),"Cannot publish the exported UI");
#else
    fs::rename(source, destination);
#endif
}
struct OwnedStage {
    fs::path path, root;
    ~OwnedStage() {
        try {
            if (!path.empty() && Inside(path,root) && SamePath(fs::weakly_canonical(path),path) &&
                path.filename().u8string().rfind(".send-",0) == 0) fs::remove_all(path);
        } catch (...) { }
    }
};
std::set<fs::path> Inventory(const fs::path& directory) {
    std::set<fs::path> result;
    for (fs::recursive_directory_iterator it(directory), end; it != end; ++it) {
        const auto relative = it->path().lexically_relative(directory);
        CheckedPath(directory,relative);
        if (it->is_regular_file()) result.insert(relative);
        else if (!it->is_directory()) throw std::runtime_error("Unsupported export file type: " + relative.u8string());
    }
    return result;
}
std::string ComponentCmake(const std::set<fs::path>& files, bool keyboard) {
    std::string output = "# Generated for ESPOS. Keep application logic outside this directory.\n"
        "idf_build_get_property(espos_ui_build_dir BUILD_DIR)\n"
        "include(\"${espos_ui_build_dir}/generated/espos_components.cmake\")\n"
        "if(NOT ESPOS_USE_LVGL OR NOT ESPOS_PROFILE STREQUAL \"full\")\n"
        "    idf_component_register()\n    return()\nendif()\n"
        "idf_component_register(SRCS\n";
    for (const auto& relative : files)
        if (!relative.has_parent_path() && relative.extension() == ".c")
            output += "    \"" + relative.generic_u8string() + "\"\n";
    output += "    INCLUDE_DIRS \".\"\n    REQUIRES lvgl";
    if (keyboard) output += " AdvancedKeyboard";
    output += ")\n"
        "target_compile_features(${COMPONENT_LIB} PUBLIC c_std_11)\n"
        "target_compile_definitions(${COMPONENT_LIB} PRIVATE UI_USE_STATIC_TEXT=1)\n";
    if (files.count("espos_managed_keyboard.c"))
        output += "# The ESP-OS wrapper fits project-managed keyboards to the hardware viewport.\n"
            "set_property(SOURCE ui.c APPEND PROPERTY COMPILE_DEFINITIONS\n"
            "    ui_init=espos_generated_ui_init ui_deinit=espos_generated_ui_deinit)\n";
    if (files.count("_espos/ScalingInputCompat.cmake"))
        output += "include(\"${CMAKE_CURRENT_LIST_DIR}/_espos/ScalingInputCompat.cmake\")\n"
            "espos_apply_scaling_input_compat()\n";
    if (files.count("advanced_keyboard/TextareaInputMode.c"))
        output += ESPOSProtobuf::InputModeCompatibilityCmake("advanced_keyboard/TextareaInputMode.c");
    return output;
}

// The upstream generator uses authored logical coordinates. Fit their whole
// rendered tree without rewriting the document, font assets or child geometry.
// Immutable design dimensions and per-instance baselines prevent resize drift.
std::string CompiledManagedKeyboardSource(const json& document) {
    std::ostringstream records, screens;
    size_t count = 0;
    for (size_t screen = 0; screen < Serialization::ProjectScreens::Count(document); ++screen) {
        const auto& definition = Serialization::ProjectScreens::Multiple(document) ? document.at("screens").at(screen) : document;
        const auto canvas = definition.value("canvas", definition.value("screen", json::object()));
        screens << "    {" << canvas.value("width", 320) << ", " << canvas.value("height", 240) << "},\n";
        if (!definition.contains("obj")) continue;
        for (const auto& record : definition.at("obj")) {
            if (!record.contains("advancedKeyboard") || !record.at("advancedKeyboard").value("screenManaged", false)) continue;
            const auto height = record.at("base").at("coords").at("height").get<int32_t>();
            records << "    {" << screen << ", " << record.at("oid").get<int32_t>() << ", " << height << "},\n";
            ++count;
        }
    }
    return std::string("#define ESPOS_UI_MANAGED_KEYBOARD_COUNT ") + std::to_string(count) + "\n" +
        "#define ESPOS_UI_SCREEN_COUNT " + std::to_string(Serialization::ProjectScreens::Count(document)) + "\n" +
        R"ESPOS(/* ESPOS_SCREEN_VIEWPORT v1: whole-UI aspect fit from the immutable authored canvas. */
#include "ui.h"
#include "espos_ui_viewport.h"
#if ESPOS_UI_MANAGED_KEYBOARD_COUNT
#include "advanced_keyboard/include/lv_advanced_keyboard.h"
#include "espos_managed_keyboard_viewport.h"
#endif

bool espos_generated_ui_init(void);
void espos_generated_ui_deinit(void);

static const struct { int32_t width, height; } espos_screen_designs[] = {
)ESPOS" + screens.str() + R"ESPOS(};
static lvgl_runtime_screen_viewport_t espos_screen_baselines[ESPOS_UI_SCREEN_COUNT];
static lv_obj_t *espos_watched_screens[ESPOS_UI_SCREEN_COUNT];
static lv_display_t *espos_managed_display;
static lv_obj_t *espos_viewport_backdrop;
static bool espos_managed_refitting;

#if ESPOS_UI_MANAGED_KEYBOARD_COUNT
typedef struct {
    size_t screen;
    int32_t object_id;
    int32_t authored_height;
} espos_managed_keyboard_t;

static const espos_managed_keyboard_t espos_managed_keyboards[] = {
)ESPOS" + records.str() + R"ESPOS(};
static lv_obj_t *espos_managed_fields[ESPOS_UI_MANAGED_KEYBOARD_COUNT];
static bool espos_managed_reopen[ESPOS_UI_MANAGED_KEYBOARD_COUNT];
#endif

static void espos_viewport_backdrop_deleted(lv_event_t *event)
{
    (void)event;
    espos_viewport_backdrop = NULL;
}

static bool espos_update_viewport_backdrop(void)
{
    lv_obj_t *active = espos_managed_display ? lv_display_get_screen_active(espos_managed_display) : NULL;
    bool owned = false;
    for (size_t i = 0; i < ESPOS_UI_SCREEN_COUNT; ++i)
        if (ui_get_screen(i) == active && active) { owned = true; break; }
    if (!owned) { lvgl_runtime_update_viewport_backdrop(espos_viewport_backdrop, NULL); return true; }
    if (!espos_viewport_backdrop) {
        espos_viewport_backdrop = lvgl_runtime_create_viewport_backdrop(espos_managed_display);
        if (!espos_viewport_backdrop) return false;
        if (!lv_obj_add_event_cb(espos_viewport_backdrop, espos_viewport_backdrop_deleted, LV_EVENT_DELETE, NULL)) {
            lv_obj_delete(espos_viewport_backdrop); return false;
        }
    }
    lvgl_runtime_update_viewport_backdrop(espos_viewport_backdrop, active);
    return true;
}

static bool espos_refit_managed_keyboards(void)
{
    if (espos_managed_refitting) return true;
    espos_managed_refitting = true;
    bool fitted = true;
#if ESPOS_UI_MANAGED_KEYBOARD_COUNT
    /* Restore every Reveal before changing a shared screen transform. */
    for (size_t i = 0; i < ESPOS_UI_MANAGED_KEYBOARD_COUNT; ++i) {
        const espos_managed_keyboard_t *definition = &espos_managed_keyboards[i];
        lv_obj_t *keyboard = ui_get_object(definition->screen, definition->object_id);
        espos_managed_fields[i] = keyboard ? lv_advanced_keyboard_get_textarea(keyboard) : NULL;
        espos_managed_reopen[i] = keyboard && espos_managed_fields[i] && !lv_obj_is_hidden(keyboard);
        if (espos_managed_fields[i]) lv_advanced_keyboard_set_textarea(keyboard, NULL);
    }
#endif
    for (size_t i = 0; i < ESPOS_UI_SCREEN_COUNT; ++i) {
        lv_obj_t *screen = ui_get_screen(i);
        if (screen && !lvgl_runtime_fit_screen_viewport(screen, &espos_screen_baselines[i],
                espos_screen_designs[i].width, espos_screen_designs[i].height)) fitted = false;
    }
#if ESPOS_UI_MANAGED_KEYBOARD_COUNT
    for (size_t i = 0; i < ESPOS_UI_MANAGED_KEYBOARD_COUNT; ++i) {
        const espos_managed_keyboard_t *definition = &espos_managed_keyboards[i];
        lv_obj_t *keyboard = ui_get_object(definition->screen, definition->object_id);
        if (keyboard) lvgl_runtime_fit_managed_keyboard_viewport(keyboard, definition->authored_height);
    }
    for (size_t i = 0; i < ESPOS_UI_MANAGED_KEYBOARD_COUNT; ++i) {
        const espos_managed_keyboard_t *definition = &espos_managed_keyboards[i];
        lv_obj_t *keyboard = ui_get_object(definition->screen, definition->object_id);
        if (keyboard && espos_managed_reopen[i] && lv_obj_is_valid(espos_managed_fields[i]))
            lv_advanced_keyboard_set_textarea(keyboard, espos_managed_fields[i]);
    }
#endif
    if (!espos_update_viewport_backdrop()) fitted = false;
    espos_managed_refitting = false;
    return fitted;
}

static void espos_viewport_screen_event(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_SCREEN_LOADED) (void)espos_refit_managed_keyboards();
    else if (code == LV_EVENT_SCREEN_UNLOADED) lvgl_runtime_update_viewport_backdrop(espos_viewport_backdrop, NULL);
}

static void espos_managed_display_event(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE) espos_managed_display = NULL;
    else if (code == LV_EVENT_RESOLUTION_CHANGED) (void)espos_refit_managed_keyboards();
}

static void espos_unwatch_managed_display(void)
{
    if (espos_managed_display)
        lv_display_remove_event_cb_with_user_data(espos_managed_display, espos_managed_display_event, NULL);
    espos_managed_display = NULL;
}

bool ui_init(void)
{
    espos_unwatch_managed_display();
    if (!espos_generated_ui_init()) return false;
    espos_managed_display = lv_display_get_default();
    if (!espos_managed_display || !lv_display_add_event_cb(espos_managed_display, espos_managed_display_event, LV_EVENT_ALL, NULL)) {
        espos_managed_display = NULL;
        espos_generated_ui_deinit();
        return false;
    }
    for (size_t i = 0; i < ESPOS_UI_SCREEN_COUNT; ++i) {
        lv_obj_t *screen = ui_get_screen(i);
        if (screen != espos_watched_screens[i]) {
            espos_screen_baselines[i].captured = false;
            espos_watched_screens[i] = screen;
            if (screen && !lv_obj_add_event_cb(screen, espos_viewport_screen_event, LV_EVENT_ALL, NULL)) {
                ui_deinit(); return false;
            }
        }
    }
    if (!espos_refit_managed_keyboards()) { ui_deinit(); return false; }
    return true;
}

void ui_deinit(void)
{
    espos_unwatch_managed_display();
    if (espos_viewport_backdrop) lv_obj_delete(espos_viewport_backdrop);
    espos_generated_ui_deinit();
    for (size_t i = 0; i < ESPOS_UI_SCREEN_COUNT; ++i) {
        espos_screen_baselines[i].captured = false;
        espos_watched_screens[i] = NULL;
    }
}
)ESPOS";
}

// Modern snapshots store local overrides in nativeStyles. Legacy "style" and
// button state styles also contain resolved theme defaults, which the upstream
// C generator otherwise interprets as authored overrides (including gradients).
// Normalize only the device copy; keep the editable project byte-for-byte in
// the same JSON representation so old documents and future editing keep working.
void PrepareCompiledStyles(json& value) {
    if (value.is_array()) {
        for (auto& child : value) PrepareCompiledStyles(child);
    } else if (value.is_object()) {
        // Includes nested partBases passed directly to Generator::base().
        if (Serialization::HasNativeStyleSnapshot(value)) value.erase("style");
        auto base = value.find("base");
        if (base != value.end() && base->is_object() && Serialization::HasNativeStyleSnapshot(*base)) {
            auto button = value.find("button");
            if (button != value.end() && button->is_object()) button->erase("styles");
        }
        for (auto& child : value) PrepareCompiledStyles(child);
    }
}

void EmbedBuiltinPrediction(json& document) {
    std::vector<json*> keyboards;
    std::function<void(json&)> walk = [&](json& value) {
        if (value.is_array()) { for (auto& child : value) walk(child); return; }
        if (!value.is_object()) return;
        if (value.contains("advancedKeyboard") && value["advancedKeyboard"].is_object()) {
            const auto settings = Serialization::AdvancedKeyboard::Normalize(value["advancedKeyboard"]);
            if (settings.value("trieId","") == "builtin-en-us") keyboards.push_back(&value["advancedKeyboard"]);
        }
        for (auto& child : value.items()) if (child.key() != "tries") walk(child.value());
    };
    walk(document);
    if (keyboards.empty()) return;
    const void* trie = nullptr; const void* index = nullptr;
    size_t trieBytes = 0, indexBytes = 0;
    if (!lv_advanced_keyboard_get_builtin_trie(&trie,&trieBytes,&index,&indexBytes))
        throw std::runtime_error("The editor's built-in English prediction model is unavailable");
    auto catalog = document.value("tries",json::array());
    const auto encoded = base64_encode(static_cast<const unsigned char*>(trie),static_cast<unsigned>(trieBytes));
    const auto encodedIndex = base64_encode(static_cast<const unsigned char*>(index),static_cast<unsigned>(indexBytes));
    std::string id = "espos-embedded-en-us";
    for (size_t suffix = 0;;++suffix) {
        bool exists = false;
        for (const auto& record : catalog) if (record.value("id","") == id) { exists = true; break; }
        if (!exists) break;
        id = "espos-embedded-en-us-"+std::to_string(suffix+1);
    }
    catalog.push_back({{"id",id},{"name","Embedded English prediction"},{"format","ngtr"},
                       {"data",encoded},{"indexData",encodedIndex}});
    document["tries"] = Serialization::ProjectTries::Normalize(catalog);
    for (auto* settings : keyboards) (*settings)["trieId"] = id;
}
}

std::string ValidateTarget(const std::filesystem::path& directory) {
    try { ProjectRoot(directory); return {}; }
    catch (const std::exception& error) { return error.what(); }
}

Result Send(json document, const fs::path& sourceDirectory, const fs::path& projectDirectory, const std::string& format) {
    if(format!="c"&&format!="protobuf")throw std::invalid_argument("ESP-OS output must be c or protobuf");
    const auto root = ProjectRoot(projectDirectory);
    const auto state = root / ".creator/ui";
    fs::create_directories(state);
    CheckedPath(root,".creator/ui");
    CheckedPath(root,"Keyboard/CMakeLists.txt");
    const auto lockPath = state / ".send-lock";
    if (!fs::create_directory(lockPath)) throw std::runtime_error("Another UI export is already updating this project");
    struct Lock { fs::path path; ~Lock(){std::error_code ignored;fs::remove(path,ignored);} } lock{lockPath};
    OwnedStage stage{state / (".send-" + Nonce()),state};
    if (!fs::create_directory(stage.path)) throw std::runtime_error("Could not create an export stage");
    // Embed external image references in the editable copy, just as C export does.
    CGeneration::EmbedLocalImages(document, sourceDirectory);
    const auto keyboardCmakePath = root / "Keyboard/CMakeLists.txt";
    if (!fs::is_regular_file(keyboardCmakePath)) throw std::runtime_error("The target project has no Keyboard component");
    const auto oldKeyboardCmake = Read(keyboardCmakePath);
    auto keyboardCmake = oldKeyboardCmake;
    if (keyboardCmake.find("# ESPOS_GENERATED_UI_STARTUP v1") == std::string::npos) {
        const auto position = keyboardCmake.find("idf_component_register(");
        if (position == std::string::npos || keyboardCmake.find("idf_component_register(",position+1) != std::string::npos)
            throw std::runtime_error("The customized Keyboard CMake file needs the generated UI startup hook integrated manually");
        keyboardCmake.insert(position,ESPOSAdapterResources::StartupHook());
    }
    if (keyboardCmake.find("# ESPOS_GENERATED_UI_DEFINITIONS v1") == std::string::npos)
        keyboardCmake += std::string("\n")+ESPOSAdapterResources::DefinitionsHook();
    CCodeGenerator generator;
    generator.SetTargetVersion("9.6");
    generator.SetSourceDirectory(sourceDirectory.u8string());
    json summary;
    auto exported = Serialization::ProjectScreens::Device(document);
    if (format == "c") PrepareCompiledStyles(exported);
    EmbedBuiltinPrediction(exported);
    if (!generator.LoadProject(exported) || !generator.Preflight(summary))
        throw std::runtime_error(generator.GetLastError());
    if (format == "c") {
        if (!generator.ExportProject(stage.path.u8string())) throw std::runtime_error(generator.GetLastError());
        const auto managedKeyboard = CompiledManagedKeyboardSource(exported);
        if (!managedKeyboard.empty()) {
            const auto resources = ESPOSProtobuf::Files();
            const auto viewport = resources.find("runtime/Runtime/common/ManagedKeyboardViewport.h");
            const auto screenViewport = resources.find("runtime/Runtime/common/ScreenViewport.h");
            if (viewport == resources.end() || screenViewport == resources.end()) throw std::runtime_error("The ESP-OS runtime lacks the shared screen/keyboard viewport helpers");
            Write(stage.path / "espos_managed_keyboard.c", managedKeyboard);
            Write(stage.path / "espos_managed_keyboard_viewport.h", viewport->second);
            Write(stage.path / "espos_ui_viewport.h", screenViewport->second);
            for(const auto* name : {"ScalingInputCompat.py", "ScalingInputCompat.cmake"}) {
                const auto inputCompat = resources.find(std::string("runtime/Runtime/compat/") + name);
                if(inputCompat == resources.end())throw std::runtime_error("The ESP-OS runtime lacks scaling input compatibility resources");
                Write(stage.path / "_espos" / name,inputCompat->second);
            }
        }
    } else {
        Serialization::ProjectTries::PruneUnused(exported);
        exported["runtimeTarget"] = "9.6";
        const auto bytes = Serialization::Protobuf::Encode(Serialization::EntityKind::Project,"project",exported);
        for (const auto& resource : ESPOSProtobuf::Files()) {
            const auto relative = fs::u8path(resource.first);
            CheckedPath(stage.path,relative);
            Write(stage.path / relative,resource.second);
        }
        Write(stage.path / "project.pb",std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        Write(stage.path / "ui_requirements.h",summary.at("requirements").get<std::string>());
    }
    Write(stage.path / "project.json",document.dump(2) + "\n");
    Write(stage.path / "_espos/GeneratedUIStartup.cpp",ESPOSAdapterResources::StartupSource());
    auto files = Inventory(stage.path);
    const bool keyboard = format == "protobuf" || fs::exists(stage.path / "advanced_keyboard");
    if(format == "c") Write(stage.path / "CMakeLists.txt",ComponentCmake(files, keyboard));
    std::set<std::string> requirements, disabledRequirements;
    const auto requirementsText = Read(stage.path / "ui_requirements.h");
    std::istringstream lines(requirementsText);
    for (std::string line; std::getline(lines,line);) {
        const std::string prefix = line.rfind("#error Disable ",0)==0 ? "#error Disable " : "#error Enable ";
        if (line.rfind(prefix,0) == 0) {
            const auto end = line.find(' ',prefix.size());
            (prefix=="#error Enable " ? requirements : disabledRequirements).insert(line.substr(prefix.size(),end-prefix.size()));
        }
    }
    if(format == "protobuf") for(const auto& requirement:ESPOSProtobuf::AdditionalRequirements()) requirements.insert(requirement);
    std::string defaults="# Required by the UI sent from LVGL UI Creator.\n";
    for(const auto& macro:requirements) {
        if(macro.rfind("LV_ADVANCED_KEYBOARD_USE_",0)==0) {
            defaults+="# "+macro+" is supplied by ESPOS's shared AdvancedKeyboard component.\n";
        } else {
            if(!ESPOSAdapterResources::HasSDKMacro(macro) && macro!="COMPILER_CXX_EXCEPTIONS" && macro!="COMPILER_CXX_RTTI")
                throw std::runtime_error("No ESP-IDF configuration mapping for required feature "+macro);
            defaults+="CONFIG_"+macro+"=y\n";
        }
    }
    for(const auto& macro:disabledRequirements) {
        if(!ESPOSAdapterResources::HasSDKMacro(macro))throw std::runtime_error("No ESP-IDF LVGL configuration mapping for disabled feature "+macro);
        defaults+="# CONFIG_"+macro+" is not set\n";
    }
    Write(stage.path/"espos_ui_sdkconfig.defaults",defaults);
    files=Inventory(stage.path);
    const auto destination = root / "components/GeneratedUI";
    fs::path backup;
    if (fs::exists(destination)) {
        if (!fs::is_directory(destination)) throw std::runtime_error("GeneratedUI is not a directory");
        const auto previousFiles = Inventory(destination);
        if (!previousFiles.count("espos-ui.json")) throw std::runtime_error("GeneratedUI is not an owned export; its files were preserved");
        const auto previous = ReadJson(destination / "espos-ui.json");
        if (previous.value("format",0) != 1 || previous.value("generator","") != owner || !previous.contains("files") || !previous["files"].is_array())
            throw std::runtime_error("The existing UI export has an unsupported ownership marker");
        std::set<fs::path> managed;
        for (const auto& value : previous["files"]) {
            if (!value.is_string()) throw std::runtime_error("Invalid generated UI file inventory");
            auto relative = fs::u8path(value.get<std::string>());
            CheckedPath(destination,relative);
            managed.insert(relative);
        }
        managed.insert("espos-ui.json");
        // Preserve unknown application additions. Never replace a path that the
        // exporter did not previously own with a newly generated asset.
        for (const auto& relative : previousFiles) if (!managed.count(relative)) {
            if (files.count(relative)) throw std::runtime_error("A handwritten file conflicts with a generated output: " + relative.u8string());
            fs::create_directories((stage.path / relative).parent_path());
            fs::copy_file(destination / relative,stage.path / relative);
        }
        CheckedPath(root,".creator/ui/backups");
        fs::create_directories(state / "backups");
        backup = state / "backups" / ("ui-" + Nonce());
    }
    json names = json::array();
    for (const auto& relative : files) names.push_back(relative.generic_u8string());
    json marker={{"format",1},{"generator",owner},{"lvgl","9.6"},{"entry","ui_init"},{"integration",format},
        {"editableProject","project.json"},{"advancedKeyboard",keyboard},{"requirements",requirements},
        {"disabledRequirements",disabledRequirements},{"files",names}};
    Write(stage.path / "espos-ui.json",marker.dump(2)+"\n");
    CheckedPath(root,"components");
    fs::create_directories(root / "components");
    bool hookChanged = false, oldMoved = false;
    try {
        if (keyboardCmake != oldKeyboardCmake) {
            CheckedPath(root,"Keyboard/CMakeLists.txt");
            if (Read(keyboardCmakePath) != oldKeyboardCmake) throw std::runtime_error("Keyboard CMake changed while the UI was exporting");
            CheckedPath(root,".creator/ui/backups");
            Write(state / "backups" / ("Keyboard-CMakeLists-"+Nonce()+".txt"),oldKeyboardCmake);
            Replace(keyboardCmakePath,keyboardCmake);
            hookChanged = true;
        }
        if (!backup.empty()) { MoveExclusive(destination,backup);oldMoved = true; }
        MoveExclusive(stage.path,destination);
    }
    catch (...) {
        if (hookChanged) {
            try { if(Read(keyboardCmakePath)==keyboardCmake)Replace(keyboardCmakePath,oldKeyboardCmake); }
            catch (...) { /* The backup remains available for a manual restore. */ }
        }
        if (oldMoved) {
            try { MoveExclusive(backup,destination); }
            catch (const std::exception& restore) { throw std::runtime_error("UI export stopped; previous files are retained at " + backup.u8string() + ". " + restore.what()); }
        }
        throw;
    }
    stage.path.clear();
    return {destination,backup,files.size()+1};
}
}

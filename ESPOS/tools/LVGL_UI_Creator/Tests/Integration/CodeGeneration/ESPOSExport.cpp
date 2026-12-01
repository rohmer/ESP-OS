#include "ESPOSExport.h"
#include <Serialization/ObjectSerializer.h>
#include <Serialization/ImageAsset.h>
#include <Serialization/Protobuf.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <chrono>

namespace fs=std::filesystem;
using json=nlohmann::json;
namespace {
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Put(const fs::path& path,const std::string& data){fs::create_directories(path.parent_path());std::ofstream(path,std::ios::binary)<<data;}
std::string Get(const fs::path& path){std::ifstream file(path,std::ios::binary);Require(bool(file),"Missing expected file");return {std::istreambuf_iterator<char>(file),{}};}
std::map<fs::path,std::string> Snapshot(const fs::path& root){std::map<fs::path,std::string> result;for(const auto& item:fs::recursive_directory_iterator(root))if(item.is_regular_file())result.emplace(item.path().lexically_relative(root),Get(item.path()));return result;}
template<class Function>void Fails(Function function){bool failed=false;try{function();}catch(const std::exception&){failed=true;}Require(failed,"Expected a protected export to fail");}
struct Fixture {
    fs::path parent=fs::canonical(fs::temp_directory_path());
    fs::path root=parent/(".uicreator-espos-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path project=root/"firmware";
    Fixture(){fs::create_directories(project);Put(project/"project.json",R"({"format":1,"generator":"ESPOS Project Creator","name":"firmware","target":"esp32s3","profile":"minimal","lvgl":false})");Put(project/"CMakeLists.txt","project(firmware)\n");Put(project/"espos.yaml","espos:\n  name: firmware\n  profile: minimal\nlvgl:\n  enabled: false\n");Put(project/"main/main.cpp","// preserve application code\n");Put(project/"Keyboard/CMakeLists.txt","# user customization\nidf_component_register(SRCS ${display_sources} PRIV_REQUIRES ${display_requires})\n");}
    ~Fixture(){try{if(fs::weakly_canonical(root).parent_path()==parent&&root.filename().u8string().rfind(".uicreator-espos-test-",0)==0)fs::remove_all(root);}catch(...){}}
};
json Document(bool keyboard=false){
    json objects=json::array();
    auto* label=Serialization::ObjectSerializer::Create(keyboard?"textarea":"label");Require(label,"Cannot create fixture widget");
    if(!keyboard)lv_label_set_text(label,"Sent from UI Creator");
    auto record=Serialization::ObjectSerializer::SerializeObject(label);record["oid"]=1;record["par"]=-1;objects.push_back(record);lv_obj_delete(label);
    if(keyboard){auto* object=Serialization::ObjectSerializer::Create("advancedKeyboard");Require(object,"Cannot create Advanced Keyboard fixture");auto r=Serialization::ObjectSerializer::SerializeObject(object);r["oid"]=2;r["par"]=-1;r["advancedKeyboard"]["targetOid"]=1;objects.push_back(r);lv_obj_delete(object);}
    return {{"canvas",{{"width",800},{"height",480}}},{"obj",objects},{"variables",json::array()}};
}
struct SourceFixture : Fixture {
    SourceFixture(){
        fs::remove(project/"project.json");
        Put(project/"CMakeLists.txt","cmake_minimum_required(VERSION 3.22)\nproject(ESPOS)\n");
        Put(project/"tools/python/espos_config.py","# ESP-OS configuration validator fixture\n");
        Put(project/"tools/advanced_keyboard_dependency.cmake","# explicit keyboard dependency fixture\n");
        Put(project/"main/CMakeLists.txt","# source main component\n");
        Put(project/"third_party/freertos/CMakeLists.txt","# bundled ESP-OS kernel fixture\n");
    }
};
void TestSourceTargetHandoff(){
    for(const auto* format:{"c","protobuf"}){
        SourceFixture fixture;
        const auto before=Snapshot(fixture.project);
        Require(ESPOSExport::ValidateTarget(fixture.project).empty(),"A complete metadata-free ESP-OS source tree was rejected");
        Require(Snapshot(fixture.project)==before,"Source target validation wrote project files");
        const auto sent=ESPOSExport::Send(Document(),fixture.root,fixture.project,format);
        Require(sent.componentDirectory==fixture.project/"components/GeneratedUI","Source handoff targeted the wrong project");
        Require(!fs::exists(fixture.project/"project.json"),"Source handoff invented Creator ownership metadata");
        Require(Get(fixture.project/"espos.yaml")==before.at("espos.yaml"),"Source handoff changed YAML/profile/display settings");
        Require(Get(fixture.project/"main/main.cpp")==before.at("main/main.cpp")&&
                Get(fixture.project/"main/CMakeLists.txt")==before.at("main/CMakeLists.txt")&&
                Get(fixture.project/"CMakeLists.txt")==before.at("CMakeLists.txt"),"Source handoff changed application or root build files");
        const auto marker=json::parse(Get(sent.componentDirectory/"espos-ui.json"));
        Require(marker["integration"]==format&&marker["entry"]=="ui_init","Source handoff lost its requested integration format");
        Require(fs::is_regular_file(sent.componentDirectory/"_espos/GeneratedUIStartup.cpp")&&
                fs::is_regular_file(sent.componentDirectory/"espos_ui_sdkconfig.defaults"),"Source handoff omitted its startup/SDK requirements");
        Require(fs::is_regular_file(sent.componentDirectory/(std::string(format)=="c"?"ui.c":"project.pb")),"Source handoff omitted C/Protobuf output");
        Require(ESPOSExport::ValidateTarget(fixture.project).empty(),"Exported metadata-free source target could not reopen");
    }
}
void TestSourceTargetProtection(){
    SourceFixture fixture;
    for(const auto* name:{"tools/python/espos_config.py","tools/advanced_keyboard_dependency.cmake","main/CMakeLists.txt",
            "Keyboard/CMakeLists.txt","third_party/freertos/CMakeLists.txt"}){
        const auto original=Get(fixture.project/name);fs::remove(fixture.project/name);
        const auto before=Snapshot(fixture.project);
        Require(!ESPOSExport::ValidateTarget(fixture.project).empty(),"An incomplete source target was accepted");
        Fails([&]{ESPOSExport::Send(Document(),fixture.root,fixture.project);});
        Require(Snapshot(fixture.project)==before,"Rejected source target export changed files");
        Put(fixture.project/name,original);
    }
    const auto cmake=Get(fixture.project/"CMakeLists.txt");Put(fixture.project/"CMakeLists.txt","project(unrelated)\n");
    Require(!ESPOSExport::ValidateTarget(fixture.project).empty(),"An unrelated metadata-free CMake project was accepted");
    Put(fixture.project/"CMakeLists.txt",cmake);
    for(const auto* metadata:{"{}\n","not JSON\n","[]\n",
            "{\"format\":1,\"generator\":\"Other Tool\",\"name\":\"firmware\"}\n",
            "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"name\":\"another-project\"}\n"}){
        Put(fixture.project/"project.json",metadata);const auto before=Snapshot(fixture.project);
        Require(!ESPOSExport::ValidateTarget(fixture.project).empty(),"Invalid generated metadata fell back to source acceptance");
        Fails([&]{ESPOSExport::Send(Document(),fixture.root,fixture.project);});
        Require(Snapshot(fixture.project)==before,"Invalid metadata source fallback changed files");
    }
}
void TestSendAndReplace(){
    Fixture fixture;
    const auto original=Snapshot(fixture.project);
    const auto sent=ESPOSExport::Send(Document(),fixture.root,fixture.project);
    Require(sent.componentDirectory==fixture.project/"components/GeneratedUI","Export went to wrong component");
    Require(fs::is_regular_file(sent.componentDirectory/"ui.c")&&fs::is_regular_file(sent.componentDirectory/"_espos/GeneratedUIStartup.cpp"),"UI source/startup missing");
    const auto startup=Get(sent.componentDirectory/"_espos/GeneratedUIStartup.cpp");
    for(const auto* api:{"begin_boot_screen(","boot_screen_status(","update_boot_progress(","finish_boot_screen(",
                        "begin_startup(","startup_status(","stop_application_startup(","stop_startup("})
        Require(startup.find(api)!=std::string::npos,"Exported startup lacks the ESPOS boot/readiness API");
    const auto marker=json::parse(Get(sent.componentDirectory/"espos-ui.json"));
    Require(marker["entry"]=="ui_init"&&marker["editableProject"]=="project.json","Handoff metadata mismatch");
    Require(Get(sent.componentDirectory/"CMakeLists.txt").find("idf_component_register")!=std::string::npos,"Export is not an ESP-IDF component");
    Require(Get(sent.componentDirectory/"CMakeLists.txt").find("NOT ESPOS_USE_LVGL")!=std::string::npos,"Minimal hardware builds must not compile a stored UI");
    Require(fs::is_regular_file(sent.componentDirectory/"espos_ui_sdkconfig.defaults"),"Required LVGL defaults were not sent");
    Require(Get(fixture.project/"Keyboard/CMakeLists.txt").find("# user customization")!=std::string::npos,"Startup update lost project edits");
    Require(Get(fixture.project/"Keyboard/CMakeLists.txt").find("ESPOS_GENERATED_UI_STARTUP v1")!=std::string::npos,"Legacy startup was not connected");
    Require(Get(fixture.project/"Keyboard/CMakeLists.txt").find("generated/espos_components.cmake")!=std::string::npos,"Legacy dependency scan cannot read ESPOS settings");
    Require(Get(fixture.project/"main/main.cpp")==original.at("main/main.cpp")&&Get(fixture.project/"espos.yaml")==original.at("espos.yaml"),"Sending a UI changed application code or hardware settings");
    Put(sent.componentDirectory/"application-notes.txt","keep handwritten additions\n");
    const auto previousCode=Get(sent.componentDirectory/"ui.c");
    const auto updated=ESPOSExport::Send(Document(),fixture.root,fixture.project);
    Require(fs::is_directory(updated.backupDirectory),"Previous export was not retained");
    Require(Get(updated.backupDirectory/"ui.c")==previousCode,"Export backup changed prior UI source");
    Require(Get(sent.componentDirectory/"application-notes.txt")=="keep handwritten additions\n","A handwritten component addition was removed");
}
void TestProtobufRuntimeHandoff(){
    Fixture fixture;const auto original=Document(true);
    const auto compiled=ESPOSExport::Send(original,fixture.root,fixture.project);
    Put(compiled.componentDirectory/"application-notes.txt","retain notes across integration modes\n");
    const auto sent=ESPOSExport::Send(original,fixture.root,fixture.project,"protobuf");
    const auto marker=json::parse(Get(sent.componentDirectory/"espos-ui.json"));
    Require(marker["integration"]=="protobuf","Protobuf integration mode was not recorded");
    Require(fs::is_regular_file(sent.componentDirectory/"ui.cpp")&&!fs::exists(sent.componentDirectory/"ui.c"),"Protobuf output must use the runtime bridge instead of generated C");
    Require(fs::is_regular_file(sent.componentDirectory/"runtime/LVSerial/Device/lvserial_pb.c"),"Protobuf decoder sources were not exported");
    const auto runtimeCmake=Get(sent.componentDirectory/"CMakeLists.txt");
    Require(runtimeCmake.find("REQUIRES lvgl AdvancedKeyboard grasp")!=std::string::npos&&
            runtimeCmake.find("cxx_std_20")!=std::string::npos&&
            runtimeCmake.find("-std=c++20")!=std::string::npos,"Runtime lost its public Grasp/C++20 requirements");
    Require(Get(sent.componentDirectory/"runtime/LVSerial/Serialization/Json.h").find("grasp::Placement::PreferExternal")!=std::string::npos,
            "Runtime JSON no longer prefers PSRAM through Grasp");
    Require(!fs::exists(sent.componentDirectory/"runtime/3rdParty/JSON/json.hpp"),"Runtime exported a redundant JSON provider instead of using Grasp");
    Require(Get(sent.componentDirectory/"ui.cpp").find("lvgl_runtime_load_memory_borrowed_assets")!=std::string::npos,"Protobuf runtime bridge does not load flash payload");
    const auto payload=Get(sent.componentDirectory/"project.pb");
    const auto decoded=Serialization::Protobuf::Decode(payload.data(),payload.size());
    Require(decoded.kind==Serialization::EntityKind::Project&&decoded.data.value("runtimeTarget","")=="9.6","Exported payload is not an LVGL 9.6 device project");
    Require(decoded.data["obj"][1]["advancedKeyboard"]["trieId"]!="builtin-en-us","Protobuf firmware depends on an unavailable built-in prediction model");
    Require(!decoded.data.value("tries",json::array()).empty(),"Protobuf prediction model was pruned");
    const auto defaults=Get(sent.componentDirectory/"espos_ui_sdkconfig.defaults");
    Require(defaults.find("CONFIG_COMPILER_CXX_EXCEPTIONS=y")!=std::string::npos&&defaults.find("CONFIG_COMPILER_CXX_RTTI=y")!=std::string::npos,"Runtime compiler requirements were lost");
    Require(Get(sent.componentDirectory/"application-notes.txt")=="retain notes across integration modes\n","Mode switch removed a handwritten addition");
    Require(fs::is_regular_file(sent.backupDirectory/"ui.c"),"Mode switch did not preserve the previous compiled export");
    const auto snapshot=json::parse(Get(sent.componentDirectory/"project.json"));
    Require(snapshot["obj"][1]["advancedKeyboard"]["trieId"]==original["obj"][1]["advancedKeyboard"]["trieId"],"Runtime export changed authored prediction choice");
    const auto restored=ESPOSExport::Send(original,fixture.root,fixture.project,"c");
    Require(fs::is_regular_file(restored.componentDirectory/"ui.c")&&!fs::exists(restored.componentDirectory/"project.pb"),"Switching back to C kept stale runtime outputs");
}
void TestModernAndLegacyStyles(){
    Fixture fixture;auto document=Document();
    auto* button=Serialization::ObjectSerializer::Create("button");Require(button,"Cannot create button fixture");
    auto record=Serialization::ObjectSerializer::SerializeObject(button);lv_obj_delete(button);
    record["oid"]=2;record["par"]=-1;document["obj"].push_back(record);
    auto sent=ESPOSExport::Send(document,fixture.root,fixture.project);
    Require(Get(sent.componentDirectory/"ui.c").find("LV_GRAD_DIR_VER")==std::string::npos,"Resolved legacy defaults turned a modern flat widget into a gradient");
    Require(json::parse(Get(sent.componentDirectory/"project.json"))==document,"Compiled style normalization changed the editable snapshot");
    // An explicit native direction remains authoritative, including real gradients.
    document["obj"][1]["base"]["nativeStyles"]={{{"selector",0},{"values",{{"bg_grad_dir",int(LV_GRAD_DIR_HOR)},{"bg_grad_color",0x123456}}}}};
    sent=ESPOSExport::Send(document,fixture.root,fixture.project);
    Require(Get(sent.componentDirectory/"ui.c").find("LV_STYLE_BG_GRAD_DIR")!=std::string::npos,"Authored native gradient direction was lost");
    // Old documents lack a native snapshot and retain their legacy gradient behavior.
    document["obj"][1]["base"].erase("nativeStyles");
    document["obj"][1]["button"]["styles"]["rel"]["body"]={{"main_color",0xabcdef},{"gradColor",0x123456}};
    sent=ESPOSExport::Send(document,fixture.root,fixture.project);
    Require(Get(sent.componentDirectory/"ui.c").find("LV_GRAD_DIR_VER")!=std::string::npos,"Authored legacy gradient was lost");
    Require(json::parse(Get(sent.componentDirectory/"project.json"))==document,"Legacy style export changed the editable snapshot");
}
void TestKeyboardPredictionIsPortable(){
    Fixture fixture;const auto original=Document(true);const auto sent=ESPOSExport::Send(original,fixture.root,fixture.project);
    const auto c=Get(sent.componentDirectory/"ui.c"),cmake=Get(sent.componentDirectory/"CMakeLists.txt");
    Require(c.find("lv_advanced_keyboard_predictor_create_borrowed")!=std::string::npos,"Built-in editor prediction was not embedded for firmware");
    Require(cmake.find("AdvancedKeyboard")!=std::string::npos&&cmake.find("advanced_keyboard/*.cpp")==std::string::npos,"Export compiles duplicate keyboard engine sources");
    Require(Get(sent.componentDirectory/"espos_ui_sdkconfig.defaults").find("# CONFIG_LV_USE_ARABIC_PERSIAN_CHARS is not set")!=std::string::npos,"Logical Unicode requirement was lost");
    const auto snapshot=json::parse(Get(sent.componentDirectory/"project.json"));
    Require(snapshot["obj"][1]["advancedKeyboard"]["trieId"]==original["obj"][1]["advancedKeyboard"]["trieId"],"Editable snapshot changed the authored prediction choice");
    Require(Get(sent.componentDirectory/"espos_managed_keyboard.c").find("#define ESPOS_UI_MANAGED_KEYBOARD_COUNT 0")!=std::string::npos,
            "An ordinary authored keyboard unexpectedly acquired managed keyboard geometry");
    Require(cmake.find("ui_init=espos_generated_ui_init")!=std::string::npos&&
            fs::is_regular_file(sent.componentDirectory/"espos_ui_viewport.h"),
            "An ordinary authored keyboard did not receive the shared whole-screen fit");
}
void TestManagedKeyboardViewportExport(){
    Fixture fixture;auto document=Document(true);
    document["canvas"]["width"]=1024;document["canvas"]["height"]=600;
    document["advancedKeyboard"]={{"enabled",true},{"language","en-US"},{"height",240}};
    const auto original=document;
    const auto sent=ESPOSExport::Send(document,fixture.root,fixture.project,"c");
    Require(json::parse(Get(sent.componentDirectory/"project.json"))==original,
            "Managed keyboard viewport export changed the authored canvas or keyboard options");
    const auto shim=Get(sent.componentDirectory/"espos_managed_keyboard.c");
    const auto viewport=Get(sent.componentDirectory/"espos_managed_keyboard_viewport.h");
    Require(shim.find("LV_EVENT_RESOLUTION_CHANGED")!=std::string::npos&&
            shim.find("lv_display_remove_event_cb_with_user_data")!=std::string::npos&&
            shim.find("lvgl_runtime_fit_managed_keyboard_viewport")!=std::string::npos,
            "Compiled keyboard export lacks bounded placement, live rotation or callback cleanup");
    Require(viewport==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/common/ManagedKeyboardViewport.h"),
            "Compiled and Protobuf keyboard viewport policies differ");
    Require(Get(sent.componentDirectory/"espos_ui_viewport.h")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/common/ScreenViewport.h"),
            "Compiled and Protobuf whole-screen viewport policies differ");
    const auto cmake=Get(sent.componentDirectory/"CMakeLists.txt");
    Require(cmake.find("\"espos_managed_keyboard.c\"")!=std::string::npos&&
            cmake.find("ui_init=espos_generated_ui_init ui_deinit=espos_generated_ui_deinit")!=std::string::npos,
            "The ESP-OS component does not compile and connect its managed-keyboard shim");
    Require(cmake.find("espos_apply_scaling_input_compat()")!=std::string::npos&&
            Get(sent.componentDirectory/"_espos/ScalingInputCompat.py")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/compat/ScalingInputCompat.py")&&
            Get(sent.componentDirectory/"_espos/ScalingInputCompat.cmake")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/compat/ScalingInputCompat.cmake"),
            "Compiled C lost the audited build-only scaling input compatibility resources");
    const auto marker=json::parse(Get(sent.componentDirectory/"espos-ui.json"));
    Require(marker.dump().find("espos_managed_keyboard.c")!=std::string::npos&&
            marker.dump().find("espos_managed_keyboard_viewport.h")!=std::string::npos,
            "Managed keyboard output was omitted from export ownership metadata");
    const auto runtime=ESPOSExport::Send(document,fixture.root,fixture.project,"protobuf");
    Require(!fs::exists(runtime.componentDirectory/"espos_managed_keyboard.c")&&
            Get(runtime.componentDirectory/"runtime/Runtime/common/ManagedKeyboardViewport.h")==viewport&&
            Get(runtime.componentDirectory/"runtime/Runtime/common/ScreenViewport.h")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/common/ScreenViewport.h"),
            "Switching export modes retained a C wrapper or changed the shared viewport helper");
    Require(json::parse(Get(runtime.componentDirectory/"project.json"))==original,
            "Protobuf handoff changed authored project data");
    Require(Get(runtime.componentDirectory/"CMakeLists.txt").find("espos_apply_scaling_input_compat()")!=std::string::npos&&
            Get(runtime.componentDirectory/"runtime/Runtime/compat/ScalingInputCompat.py")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/compat/ScalingInputCompat.py")&&
            Get(runtime.componentDirectory/"runtime/Runtime/compat/ScalingInputCompat.cmake")==Get(fs::path(UICREATOR_SOURCE_ROOT)/"Runtime/compat/ScalingInputCompat.cmake"),
            "Protobuf handoff lost the audited build-only scaling input compatibility resources");
}
void TestWholeScreenFitWithoutKeyboard(){
    Fixture fixture;auto document=Document();document["canvas"]["width"]=1024;document["canvas"]["height"]=600;
    const auto sent=ESPOSExport::Send(document,fixture.root,fixture.project,"c");
    const auto source=Get(sent.componentDirectory/"espos_managed_keyboard.c");
    Require(source.find("#define ESPOS_UI_MANAGED_KEYBOARD_COUNT 0")!=std::string::npos&&
            source.find("lvgl_runtime_fit_screen_viewport")!=std::string::npos&&
            source.find("{1024, 600}")!=std::string::npos,
            "A keyboard-free application did not receive immutable whole-screen aspect fitting");
    Require(Get(sent.componentDirectory/"CMakeLists.txt").find("REQUIRES lvgl AdvancedKeyboard")==std::string::npos,
            "Whole-screen fitting added a keyboard library to an application without keyboards");
    Require(json::parse(Get(sent.componentDirectory/"project.json"))==document,
            "Whole-screen fitting rewrote the authored project");
}
void TestExternalImagesBecomePortable(){
    Fixture fixture;auto document=Document();
    auto* image=Serialization::ObjectSerializer::Create("image");Require(image,"Cannot create image fixture");
    const auto path=fs::path(UICREATOR_SOURCE_ROOT)/"Tests/Fixtures/Images/sample.png";
    Serialization::ImageAsset::LoadFromFile(image,path);
    auto record=Serialization::ObjectSerializer::SerializeObject(image);record["oid"]=2;record["par"]=-1;document["obj"].push_back(record);lv_obj_delete(image);
    const auto sent=ESPOSExport::Send(document,path.parent_path(),fixture.project);
    const auto snapshot=json::parse(Get(sent.componentDirectory/"project.json"));
    Require(snapshot.dump().find("sourceData")!=std::string::npos,"Editable snapshot lost embedded image bytes");
    const auto assets=Get(sent.componentDirectory/"ui_assets.c");
    Require(assets.find("const lv_image_dsc_t ")!=std::string::npos&&assets.find("const uint8_t ")!=std::string::npos&&
            Get(sent.componentDirectory/"ui.c").find("lv_image_set_src")!=std::string::npos,"Generated C export lost image assets");
    const auto runtime=ESPOSExport::Send(document,path.parent_path(),fixture.project,"protobuf");
    const auto payload=Get(runtime.componentDirectory/"project.pb");
    const auto decoded=Serialization::Protobuf::Decode(payload.data(),payload.size());
    Require(decoded.data.dump().find("sourceData")!=std::string::npos,"Protobuf device payload lost embedded image bytes");
}
void TestForeignOrInvalidOutputIsPreserved(){
    Fixture fixture;Put(fixture.project/"components/GeneratedUI/handwritten.c","// keep this\n");
    const auto before=Snapshot(fixture.project);Fails([&]{ESPOSExport::Send(Document(),fixture.root,fixture.project);});
    Require(Snapshot(fixture.project)==before,"An unowned component was modified");
    auto invalid=Document();invalid["obj"][0]["par"]=999;
    Fails([&]{ESPOSExport::Send(invalid,fixture.root,fixture.project);});
    Require(Snapshot(fixture.project)==before,"An invalid design changed the target project");
    Put(fixture.project/"project.json","{}\n");Require(!ESPOSExport::ValidateTarget(fixture.project).empty(),"An unrelated target was accepted");
}
}
int main(){try{lv_init();auto* display=lv_display_create(800,480);TestSourceTargetHandoff();TestSourceTargetProtection();TestSendAndReplace();TestKeyboardPredictionIsPortable();TestManagedKeyboardViewportExport();TestWholeScreenFitWithoutKeyboard();TestProtobufRuntimeHandoff();TestModernAndLegacyStyles();TestExternalImagesBecomePortable();TestForeignOrInvalidOutputIsPreserved();lv_display_delete(display);lv_deinit();std::cout<<"ESPOS C/Protobuf UI handoff, preserved source, startup, backups and embedded prediction tests passed\n";return 0;}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

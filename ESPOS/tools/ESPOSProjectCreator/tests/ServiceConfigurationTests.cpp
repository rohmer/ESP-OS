#include "ServiceConfiguration.h"
#include "FatConfiguration.h"
#include "ProjectBuild.h"
#include "Settings.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
using namespace espos::creator;
namespace {
unsigned checks=0;
void check(bool ok,const char* message) { ++checks; if(!ok) throw std::runtime_error(message); }
std::string read(const fs::path& path) { std::ifstream in(path,std::ios::binary); return {std::istreambuf_iterator<char>(in),{}}; }
void write(const fs::path& path,const std::string& bytes) { fs::create_directories(path.parent_path()); std::ofstream out(path,std::ios::binary); out<<bytes; if(!out) throw std::runtime_error("Cannot write fixture"); }
void check_partition_order(const std::string& csv) {
    std::istringstream input(csv); std::uint64_t end=0x9000;
    for(std::string row;std::getline(input,row);) {
        if(row.empty() || row.front()=='#') continue; std::istringstream fields(row); std::string value;
        for(unsigned i=0;i<4;++i) std::getline(fields,value,','); const auto offset=std::stoull(value,nullptr,0);
        std::getline(fields,value,','); const auto size=std::stoull(value,nullptr,0);
        check(offset>=end,"Generated partition rows are not ordered as required by the native ESP-IDF CSV parser"); end=offset+size;
    }
}
struct Fixture {
    fs::path parent=fs::canonical(fs::temp_directory_path());
    fs::path root=parent/(".espos-services-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path token=root/"private-token.txt",key=root/"private-key.pem",cert=root/"public-cert.pem";
    Fixture() { fs::create_directory(root); write(token,std::string(48,'t')); write(key,"-----BEGIN PRIVATE KEY-----\nAA==\n-----END PRIVATE KEY-----\n"); write(cert,"-----BEGIN CERTIFICATE-----\nAA==\n-----END CERTIFICATE-----\n"); }
    ~Fixture() { std::error_code ec; if(fs::weakly_canonical(root).parent_path()==parent && root.filename().u8string().rfind(".espos-services-",0)==0) fs::remove_all(root,ec); }
};
void configuration(Fixture& f) {
    Options o; o.source_root=fs::u8path(ESPOS_SOURCE_DIR);
    check(!detail::any_service_library(o) && validate_service_configuration(o).empty(),"Defaults must have no selected service libraries");
    check(!o.http_auto_start && !o.outbox_auto_start && o.ota_require_signed && !o.ota_auto_reboot,"Fresh network writes/update defaults are unsafe");
    auto enabled=o; enabled.mdns_service=true; check(!validate_service_configuration(enabled).empty(),"Automatic mDNS accepted no Wi-Fi"); enabled.wifi=true;
    for(const auto* host:{"device","device-42","a"}) { enabled.mdns_hostname=host; check(validate_service_configuration(enabled).empty(),"Valid mDNS label rejected"); }
    for(const auto* host:{"device.local","bad..name","-device","device-",""}) { enabled.mdns_hostname=host; check(!validate_service_configuration(enabled).empty(),"Invalid mDNS label accepted"); }
    enabled=o; enabled.ota_url="https://firmware.example.test/device.bin"; check(validate_service_configuration(enabled).empty(),"HTTPS update URL rejected");
    enabled.ota_url="https://user:secret@example.test/fw"; check(!validate_service_configuration(enabled).empty(),"Embedded OTA credentials accepted");
    enabled=o; enabled.http_service=enabled.http_auto_start=enabled.wifi=true;
    check(!validate_service_configuration(enabled).empty(),"Anonymous HTTP admin server accepted");
    enabled.http_token_file=f.token; enabled.http_token_provided=true; check(validate_service_configuration(enabled).empty(),"Authenticated HTTP server rejected");
    enabled.http_tls=true; check(!validate_service_configuration(enabled).empty(),"HTTPS without key/certificate accepted");
    enabled.http_private_key_file=f.key; enabled.http_private_key_provided=true; enabled.http_server_certificate=f.cert;
    check(validate_service_configuration(enabled).empty(),"HTTPS input file configuration rejected");
    enabled.upnp=true; enabled.upnp_http_port=enabled.http_port; check(!validate_service_configuration(enabled).empty(),"Colliding listening server ports accepted");
    enabled=o; enabled.mqtt_outbox=enabled.outbox_auto_start=true; check(!validate_service_configuration(enabled).empty(),"Automatic outbox accepted missing mount/Agent");
    enabled.outbox_auto_start=false; check(validate_service_configuration(enabled).empty(),"Manual outbox demanded Wi-Fi or automatic FAT");
    for(const auto length:{31u,97u}) { write(f.token,std::string(length,'t')); bool rejected=false; try { detail::read_service_asset(f.token,false,true); } catch(...) { rejected=true; } check(rejected,"Out of bounds token accepted"); }
    write(f.token,std::string(48,'t')+"\r\n"); check(detail::read_service_asset(f.token,false,true)==std::string(48,'t'),"Token file ending newline not handled");
    write(f.cert,read(f.cert)+read(f.key)); bool rejected=false; try { detail::read_service_asset(f.cert); } catch(...) { rejected=true; } check(rejected,"Private key would enter a public certificate asset");
    write(f.cert,"-----BEGIN CERTIFICATE-----\nAA==\n-----END CERTIFICATE-----\n");
    enabled=o; enabled.http_private_key_file=f.key; enabled.http_token_file=f.token; enabled.http_private_key_provided=enabled.http_token_provided=true;
    for(const auto& text:{detail::service_yaml(enabled),detail::service_metadata(enabled),detail::service_settings(enabled)}) {
        check(text.find(f.token.u8string())==std::string::npos && text.find(f.key.u8string())==std::string::npos,"Private source path entered nonsecret serialization");
        check(text.find(std::string(48,'t'))==std::string::npos,"Token entered nonsecret serialization");
    }
    auto round=o; round.state_queue_capacity=17; round.mdns_hostname="fixture"; round.app_state=true;
    std::istringstream settings(detail::service_settings(round)); std::string k,v;
    while(settings>>k>>std::quoted(v)) detail::read_service_setting(o,k,v);
    check(detail::same_service_configuration(o,round),"Service settings descriptor roundtrip failed");
    save_settings(f.root/"preferences",enabled); const auto loaded=load_settings(f.root/"preferences",enabled);
    check(loaded.http_private_key_file.empty() && loaded.http_token_file.empty() && !loaded.http_token_provided && !loaded.http_private_key_provided,"Private service fields survived global preferences");
    enabled=o; enabled.wifi=true; enabled.ota_manager=true; const auto layout=detail::ota_partition_table(enabled);
    check_partition_order(layout);
    check(layout.find("ota_0,app,ota_0,")!=std::string::npos && layout.find("ota_1,app,ota_1,")!=std::string::npos && layout.find("otadata,data,ota,")!=std::string::npos,"OTA lacks two app slots and OTA metadata");
    enabled.profile=Profile::Full; const auto full=detail::ota_partition_table(enabled);
    check_partition_order(full);
    check(full.find("ngram,data,0x40,0x310000,0x20000,readonly")!=std::string::npos,"OTA moved or removed the ngram partition");
    enabled.fat_filesystem=true; enabled.fat_backend=FatStorage::InternalFlash; const auto fat=detail::ota_partition_table(enabled);
    check_partition_order(fat);
    check(fat.find("storage,data,fat,0x330000,0x80000")!=std::string::npos,"OTA moved or removed FAT data");
    enabled.ota_flash_capacity_mib=16; enabled.fat_partition_size_kib=8192;
    check(detail::ota_partition_table(enabled).find("storage,data,fat,0x330000,0x800000")!=std::string::npos,"OTA declared flash capacity was ignored while sizing FAT");
    enabled.ota_slot_size_kib=4096; check(validate_service_configuration(enabled).find("slots")!=std::string::npos,"Oversized OTA slots were not rejected by capacity validation");
    enabled=o; enabled.diagnostics=enabled.diagnostics_core_dump=true; const auto crash=detail::ota_partition_table(enabled);
    check_partition_order(crash);
    check(crash.find("factory,app,factory,0x10000,0x100000")!=std::string::npos && crash.find("coredump,data,coredump,")!=std::string::npos,"Standalone crash partition changed the application layout");
    enabled.ota_manager=true; check_partition_order(detail::ota_partition_table(enabled));
}
void exports(Fixture& f) {
    Options o; o.source_root=fs::u8path(ESPOS_SOURCE_DIR); o.output_parent=f.root; o.project_name="services_export"; o.wifi=true;
    for(const auto& lib:detail::service_libraries) o.*lib.member=true;
    o.fat_filesystem=true; o.fat_backend=FatStorage::InternalFlash; o.ota_flash_capacity_mib=16; o.outbox_max_bytes=131072;
    o.http_auto_start=true; o.http_token_file=f.token; o.http_token_provided=true; o.diagnostics_core_dump=true; o.ota_require_signed=false;
    generate(o); const auto project=f.root/o.project_name;
    for(const auto& lib:detail::service_libraries) check(fs::is_regular_file(project/"components"/lib.key/"CMakeLists.txt"),"Selected component absent from export");
    check(fs::is_regular_file(project/"tools/python/service_config.py") && fs::is_regular_file(project/"partitions.ota.csv"),"Service config module or OTA partition layout missing");
    const auto metadata=read(project/"project.json"); check(metadata.find(std::string(48,'t'))==std::string::npos && metadata.find(f.token.u8string())==std::string::npos,"Export metadata disclosed a private token");
    auto restored=o; check(load_service_configuration(project,restored) && detail::same_service_configuration(o,restored),"Export service metadata failed roundtrip");
    BuildRequest request; request.project_directory=project; request.options=o;
    check(validate_project_settings(request).empty(),"Fresh service export failed Build settings gate");
    request.options.state_queue_capacity++; check(!validate_project_settings(request).empty(),"Changed service config passed Build gate");
    write(project/"build/generated/partitions.services.generated.csv",read(project/"partitions.ota.csv"));
    write(project/"sdkconfig","CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\""+(project/"build/generated/partitions.services.generated.csv").generic_u8string()+"\"\nCONFIG_ESPTOOLPY_FLASHSIZE_16MB=y\n");
    o.http_token_file.clear(); o.http_token_provided=false;
    write(project/detail::http_token_path,std::string(48,'r')); regenerate(o);
    check(read(project/detail::http_token_path)==std::string(48,'r'),"Unrelated regeneration overwrote a privately rotated token");
    check(read(project/"espos.yaml").find("  http_service:\n    enabled: true")!=std::string::npos,"Regeneration lost managed service configuration");
    o.http_auto_start=false; o.http_token_provided=true; regenerate(o);
    check(!fs::exists(project/detail::http_token_path),"Explicit blank token input did not clear the project token");
    o.http_token_provided=false; o.mdns_service=false; regenerate(o);
    check(!fs::exists(project/"components/mdns_service/CMakeLists.txt"),"Deselected owned component did not leave the export");
    const auto source=project/"components/app_state/CMakeLists.txt"; write(source,read(source)+"\n# local change\n"); bool blocked=false;
    try { regenerate(o); } catch(...) { blocked=true; } check(blocked,"Locally customized service component was silently overwritten");
}
}
int main(int argc,char** argv) {
    try { Fixture f; configuration(f); if(argc>1 && std::string(argv[1])=="--export") exports(f); std::cout<<checks<<" service configuration/export checks passed\n"; return 0; }
    catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}

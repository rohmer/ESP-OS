// ESPOS_OPTIONAL_SERVICES v1
#include "OptionalServices.h"
#include "espos_services_config.h"
#include <array>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string_view>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef ESP_PLATFORM
#include <dirent.h>
#include <unistd.h>
#else
#include <filesystem>
#ifdef _WIN32
#include <io.h>
#include <share.h>
#else
#include <unistd.h>
#endif
#endif
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#ifdef ESPOS_USE_WIFI
#include "WifiStartup.h"
#endif
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED
#include <espos/RuntimeSettings.h>
#endif
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED || ESPOS_SERVICE_HTTP_SERVICE_ENABLED
#include <grasp/json/Json.h>
#endif
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
#include <espos/Diagnostics.h>
#endif
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
#include <espos/OtaManager.h>
#endif
#if ESPOS_SERVICE_APP_STATE_ENABLED
#include <espos/AppState.h>
#endif
#if ESPOS_SERVICE_MDNS_SERVICE_ENABLED
#include <mdns_service/Service.h>
#endif
#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
#include <http_service/Service.h>
#include <espos/CronScheduler.h>
#if __has_include(<espos/TaskScheduler.h>)
#include <espos/TaskScheduler.h>
#define ESPOS_HTTP_HAS_TASK_SCHEDULER 1
#endif
#endif
#ifdef ESPOS_CONFIGURED_MQTT
#include "MqttStartup.h"
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
#include <mqtt_outbox/Outbox.h>
#endif

namespace espos::services {
namespace {
using startup::Service;
constexpr std::uint32_t bit(Service s)noexcept{return std::uint32_t{1}<<static_cast<unsigned>(s);}
constexpr char tag[]="services";
std::mutex control;
std::atomic<std::uint32_t> live{},executing{};
std::atomic<bool> workerEntered{},applicationIsReady{};
std::atomic<TaskHandle_t> workerTask{};
constexpr std::size_t stackBytes=12288;
alignas(portBYTE_ALIGNMENT) StackType_t workerStack[stackBytes/sizeof(StackType_t)];
StaticTask_t workerControl;
std::atomic<std::uint64_t> rejectedCommands{},rebootAt{};
std::atomic<esp_err_t> runtimeConfigurationError{ESP_OK};
std::uint64_t now()noexcept{return static_cast<std::uint64_t>(esp_timer_get_time()/1000);}
#if ESPOS_SERVICE_MDNS_SERVICE_ENABLED
mdns::Service discovery;
#endif
#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
http::Server admin;
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
mqtt_outbox::Outbox persistent;
std::atomic<bool> outboxAvailable{};
std::atomic<unsigned> outboxReaders{};
struct OutboxBorrow {
    bool acquired{};
    OutboxBorrow()noexcept {++outboxReaders;acquired=outboxAvailable.load();if(!acquired)--outboxReaders;}
    ~OutboxBorrow(){if(acquired)--outboxReaders;}
};
#endif
#if ESPOS_SERVICE_APP_STATE_ENABLED
struct Command {std::array<char,state::maximum_key_bytes+1> topic{};std::array<char,state::maximum_value_bytes+1> text{};std::size_t size{};};
std::array<Command,8> commands;
std::size_t commandHead{},commandCount{};
bool stateCommand(void*,std::string_view topic,std::string_view text)noexcept {
    std::lock_guard lock(control);
    if(!(live.load()&bit(Service::AppState))||commandCount==commands.size()||topic.size()>state::maximum_key_bytes||text.size()>state::maximum_value_bytes)return false;
    auto& slot=commands[(commandHead+commandCount)%commands.size()];slot={};
    std::copy(topic.begin(),topic.end(),slot.topic.begin());std::copy(text.begin(),text.end(),slot.text.begin());slot.size=text.size();++commandCount;
    if(const auto task=workerTask.load())xTaskNotifyGive(task);
    return true;
}
void sendCommands()noexcept {
    for(unsigned budget=0;budget<8;++budget) {
        Command item;
        {std::lock_guard lock(control);if(!commandCount)break;item=commands[commandHead];commandHead=(commandHead+1)%commands.size();--commandCount;}
        bool accepted=false;
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
        if(outboxAvailable.load())accepted=enqueue(item.topic.data(),item.text.data(),item.size)==ESP_OK;
        else
#endif
        {
#ifdef ESPOS_CONFIGURED_MQTT
            accepted=static_cast<bool>(mqtt_startup::configured_mqtt_agent().publish(item.topic.data(),
                {reinterpret_cast<const std::uint8_t*>(item.text.data()),item.size},mqtt::QoS::AtLeastOnce));
#endif
        }
        if(!accepted)++rejectedCommands;
    }
}
#endif

#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED || ESPOS_SERVICE_HTTP_SERVICE_ENABLED
using Json=grasp::json::Document<grasp::Placement::PreferExternal>;
#endif
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED
bool boundedJson(std::string_view text)noexcept {
    if(text.size()>settings::MaxPayload)return false;
    unsigned depth=0;bool quoted=false,escape=false;
    for(const char c:text){if(quoted){if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')quoted=false;}
        else if(c=='"')quoted=true;else if(c=='{'||c=='['){if(++depth>16)return false;}else if(c=='}'||c==']'){if(!depth)return false;--depth;}}
    return !depth&&!quoted;
}
bool readDocument(const char* key,bool secret,Json& doc,settings::Result* outcome=nullptr)noexcept {
    std::array<char,settings::MaxPayload> bytes{};settings::RecordInfo record;
    const auto result=settings::read(key,bytes.data(),bytes.size(),record,secret);if(outcome)*outcome=result;
    if(result!=settings::Result::Ok)return false;
    if(record.schemaVersion!=1||record.format!=settings::Format::Json||!boundedJson({bytes.data(),record.length})){if(outcome)*outcome=settings::Result::Corrupt;return false;}
    doc=Json::parse(bytes.data(),bytes.data()+record.length,nullptr,false);if(!doc.is_object()){if(outcome)*outcome=settings::Result::Corrupt;return false;}return true;
}
bool textField(const Json& doc,const char* key,char* output,std::size_t capacity,bool password=false)noexcept {
    const auto field=doc.find(key);if(field==doc.end())return true;if(!field->is_string())return false;
    const auto& value=field->get_ref<const Json::string_t&>();
    if(value.size()>=capacity||value.find('\0')!=value.npos||value.find_first_of("\r\n")!=value.npos)return false;
    if(!password)for(unsigned char c:value)if(c<32||c==127)return false;
    std::copy(value.begin(),value.end(),output);output[value.size()]=0;return true;
}
bool mqttDocument(const Json& doc,bool secret)noexcept {
    if(!doc.is_object())return false;
    for(const auto& item:doc.items()) {
        const std::string_view key(item.key().data(),item.key().size());
        if(secret) {if(key!="username"&&key!="password")return false;}
        else if(key!="broker"&&key!="client_id"&&key!="port"&&key!="tls"&&key!="server_name"&&key!="allow_plaintext_credentials")return false;
        if(key=="tls"||key=="allow_plaintext_credentials"){if(!item.value().is_boolean())return false;}
        else if(key=="port"){if(!item.value().is_number_unsigned()||item.value().get<std::uint64_t>()<1||item.value().get<std::uint64_t>()>65535)return false;}
        else {
            std::array<char,1025> buffer{};std::size_t capacity=key=="password"?1025:key=="broker"||key=="server_name"?254:129;
            if(!textField(doc,item.key().c_str(),buffer.data(),capacity,key=="password"))return false;
            if(key=="broker"||key=="server_name") {
                if(!buffer[0])return false;
                for(const auto c:std::string_view(buffer.data()))if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c==':'))return false;
            }
        }
    }
    return true;
}
#endif

#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
http::Result response(http::Responder& out,int code,std::string_view body)noexcept {(void)out.status(code);return out.write(body);}
bool query(std::string_view input,std::string_view name,char* output,std::size_t capacity)noexcept {
    auto hex=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;};
    for(std::size_t start=0;start<=input.size();) {
        auto end=input.find('&',start);if(end==input.npos)end=input.size();const auto part=input.substr(start,end-start);const auto equal=part.find('=');
        if(equal!=part.npos&&part.substr(0,equal)==name) {
            std::size_t length=0;for(std::size_t i=equal+1;i<part.size();++i){char c=part[i];if(c=='%'){if(i+2>=part.size())return false;const int a=hex(part[i+1]),b=hex(part[i+2]);if(a<0||b<0)return false;c=static_cast<char>(a*16+b);i+=2;}else if(c=='+')c=' ';
                if(static_cast<unsigned char>(c)<32||c==127||length+1>=capacity)return false;
                output[length++]=c;}
            output[length]=0;return true;
        }
        if(end==input.size())break;
        start=end+1;
    }
    return false;
}
http::Result statusRoute(void*,const http::RequestView&,http::Responder& out)noexcept {
    std::size_t heap=0,psram=0,queued=0;unsigned reset=0;std::uint64_t acknowledged=0;
    std::size_t minimumHeap=0,largestBlock=0,internal=0,minimumInternal=0,minimumPsram=0,stackHighWater=0;
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
    const auto health=diagnostics::snapshot();heap=health.freeHeap;psram=health.freePsram;reset=health.resetReason;
    minimumHeap=health.minimumFreeHeap;largestBlock=health.largestFreeBlock;internal=health.freeInternal;
    minimumInternal=health.minimumFreeInternal;minimumPsram=health.minimumFreePsram;stackHighWater=health.currentTaskStackHighWaterBytes;
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    {OutboxBorrow borrow;if(borrow.acquired){const auto state=persistent.status();queued=state.pending;acknowledged=state.acknowledged;}}
#endif
    unsigned otaState=0,otaResult=0;std::size_t otaRead=0,otaTotal=0;bool pending=false;
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
    const auto update=ota::status();otaState=static_cast<unsigned>(update.state);otaResult=static_cast<unsigned>(update.result);otaRead=update.bytesRead;otaTotal=update.totalBytes;pending=update.pendingValidation;
#endif
    char json[1280];std::snprintf(json,sizeof(json),"{\"uptime_ms\":%llu,\"free_heap\":%zu,\"free_psram\":%zu,\"minimum_free_heap\":%zu,\"largest_free_block\":%zu,\"free_internal\":%zu,\"minimum_free_internal\":%zu,\"minimum_free_psram\":%zu,\"current_task_stack_high_water_bytes\":%zu,\"reset_reason\":%u,\"outbox_pending\":%zu,\"outbox_acknowledged\":%llu,\"rejected_commands\":%llu,\"runtime_config_error\":%d,\"application_ready\":%s,\"ota\":{\"state\":%u,\"result\":%u,\"bytes\":%zu,\"total\":%zu,\"pending_validation\":%s}}",
        static_cast<unsigned long long>(now()),heap,psram,minimumHeap,largestBlock,internal,minimumInternal,minimumPsram,stackHighWater,reset,queued,static_cast<unsigned long long>(acknowledged),static_cast<unsigned long long>(rejectedCommands.load()),runtimeConfigurationError.load(),applicationIsReady.load()?"true":"false",otaState,otaResult,otaRead,otaTotal,pending?"true":"false");return out.write(json);
}
http::Result settingsRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED
    char key[settings::MaxKey+1]{};if(!query(req.query,"key",key,sizeof(key))||!settings::validKey(key))return response(out,400,"{\"error\":\"valid key required\"}");
    char secretText[8]{};const bool secret=query(req.query,"secret",secretText,sizeof(secretText))&&std::string_view(secretText)=="1";
    if(req.method==http::Method::Get){if(secret||std::string_view(key)=="mqtt_auth"||std::string_view(key)=="wifi")return response(out,403,"{\"error\":\"secrets are write-only\"}");
        std::array<std::uint8_t,settings::MaxPayload> bytes{};settings::RecordInfo record;const auto result=settings::read(key,bytes.data(),bytes.size(),record);
        if(result!=settings::Result::Ok)return response(out,result==settings::Result::NotFound?404:503,"{\"error\":\"setting unavailable\"}");
        if(record.format==settings::Format::Binary)(void)out.contentType("application/octet-stream");
        return out.write({bytes.data(),record.length});}
    const std::string_view body(reinterpret_cast<const char*>(req.body.data()),req.body.size());
    if(!boundedJson(body))return response(out,400,"{\"error\":\"bounded JSON required\"}");
    if(std::string_view(key)=="mqtt"||std::string_view(key)=="mqtt_auth") {
        const auto document=Json::parse(body.begin(),body.end(),nullptr,false);
        if((std::string_view(key)=="mqtt_auth")!=secret||!mqttDocument(document,secret))return response(out,400,"{\"error\":\"invalid MQTT setting or secret namespace\"}");
    }
    if(std::string_view(key)=="wifi") {
#ifdef ESPOS_USE_WIFI
        const auto document=Json::parse(body.begin(),body.end(),nullptr,false);
        if(!secret||!document.is_object()||document.size()!=2||!document.contains("ssid")||!document["ssid"].is_string()||!document.contains("password")||!document["password"].is_string())return response(out,400,"{\"error\":\"Wi-Fi requires secret=1 and ssid/password\"}");
        const auto& ssid=document["ssid"].get_ref<const Json::string_t&>();const auto& password=document["password"].get_ref<const Json::string_t&>();
        const auto result=startup::queue_wifi_credentials({ssid.data(),ssid.size()},{password.data(),password.size()});
        return response(out,result==ESP_OK?202:400,result==ESP_OK?"{\"saved_pending\":true,\"reboot_required\":true}":"{\"error\":\"Wi-Fi request rejected\"}");
#else
        return response(out,503,"{}");
#endif
    }
    char schemaText[8]{};unsigned schema=1;
    if(query(req.query,"schema",schemaText,sizeof(schemaText))){const auto parsed=std::from_chars(schemaText,schemaText+std::strlen(schemaText),schema);if(parsed.ec!=std::errc{}||*parsed.ptr||!schema||schema>65535)return response(out,400,"{\"error\":\"invalid schema\"}");}
    if((std::string_view(key)=="mqtt"||std::string_view(key)=="mqtt_auth")&&schema!=1)return response(out,400,"{\"error\":\"MQTT schema must be one\"}");
    const auto saved=settings::write(key,req.body.data(),req.body.size(),static_cast<std::uint16_t>(schema),settings::Format::Json,secret);
    if(saved!=settings::Result::Ok)return response(out,saved==settings::Result::InvalidArgument?400:503,"{\"error\":\"setting not saved\"}");
#ifdef ESPOS_CONFIGURED_MQTT
    if(std::string_view(key)=="mqtt"||std::string_view(key)=="mqtt_auth")mqtt_startup::request_reload();
#endif
    return response(out,200,"{\"saved\":true}");
#else
    (void)req;return response(out,503,"{\"error\":\"runtime settings unavailable\"}");
#endif
}
std::mutex fileManagement;
std::atomic<unsigned long> uploadSequence{};
bool directoryMode(unsigned mode)noexcept {return (mode&S_IFMT)==S_IFDIR;}
bool regularMode(unsigned mode)noexcept {return (mode&S_IFMT)==S_IFREG;}
// FAT has no symbolic links. The native test backend additionally checks each
// existing component with symlink_status so a host link cannot escape the root.
int pathStatus(const char* path,struct stat& info)noexcept {
#ifndef ESP_PLATFORM
    std::error_code error;const auto status=std::filesystem::symlink_status(path,error);
    if(error && error!=std::errc::no_such_file_or_directory)return 503;
    if(std::filesystem::is_symlink(status))return 400;
#endif
    if(::stat(path,&info))return errno==ENOENT?404:503;
    return 200;
}
int filePath(std::string_view name,bool allowRoot,bool create,std::array<char,256>& path,struct stat& info)noexcept {
    constexpr std::string_view root(ESPOS_SERVICE_FILE_ROOT);
    if(root.empty())return 503;
    if(name.empty()&&!allowRoot)return 400;
    if(!name.empty()&&(name.front()=='/'||name.find('\\')!=name.npos||name.find(':')!=name.npos))return 400;
    if(root.size()+name.size()+2>path.size())return 400;
    // Validate the complete spelling before any existence checks: malformed
    // paths remain invalid even when their first component does not exist.
    for(std::size_t start=0;start<name.size();) {
        auto end=name.find('/',start);if(end==name.npos)end=name.size();const auto part=name.substr(start,end-start);
        if(part.empty()||part=="."||part==".."||part.starts_with(".espos-upload-"))return 400;
        for(unsigned char c:part)if(c<32||c==127)return 400;
        if(end==name.size())break;
        start=end+1;if(start==name.size())return 400;
    }
    std::copy(root.begin(),root.end(),path.begin());path[root.size()]=0;
    auto result=pathStatus(path.data(),info);if(result!=200)return result;
    if(!directoryMode(info.st_mode))return 400;
    std::size_t length=root.size();
    for(std::size_t start=0;start<name.size();) {
        auto end=name.find('/',start);if(end==name.npos)end=name.size();const auto part=name.substr(start,end-start);
        if(part.empty()||part=="."||part==".."||part.starts_with(".espos-upload-"))return 400;
        for(unsigned char c:part)if(c<32||c==127)return 400;
        path[length++]='/';std::copy(part.begin(),part.end(),path.begin()+length);length+=part.size();path[length]=0;
        result=pathStatus(path.data(),info);
        if(result==404&&create&&end==name.size()){info={};return 200;}
        if(result!=200)return result;
        if(end<name.size()&&!directoryMode(info.st_mode))return 400;
        if(end==name.size())break;
        start=end+1;if(start==name.size())return 400;
    }
    return 200;
}
http::Result fileError(http::Responder& out,int code)noexcept {
    return response(out,code,code==400?"{\"error\":\"invalid relative path or symbolic link\"}":code==404?"{\"error\":\"file or directory not found\"}":"{\"error\":\"configured FAT storage unavailable\"}");
}
http::Result quoted(http::Responder& out,std::string_view value)noexcept {
    const Json text(Json::string_t(value.begin(),value.end()));
    const auto encoded=text.dump(-1,' ',false,Json::error_handler_t::replace);
    return out.write({encoded.data(),encoded.size()});
}
http::Result fileListRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {
    std::lock_guard lock(fileManagement);
    std::array<char,192> relative{};if(!req.query.empty()&&!query(req.query,"path",relative.data(),relative.size()))return fileError(out,400);
    std::array<char,256> path{};struct stat info{};const auto checked=filePath(relative.data(),true,false,path,info);
    if(checked!=200)return fileError(out,checked);
    if(!directoryMode(info.st_mode))return fileError(out,400);
    constexpr unsigned maximumEntries=64;unsigned count=0;bool truncated=false;http::Result result;
    auto entry=[&](std::string_view name)noexcept {
        if(name=="."||name==".."||name.starts_with(".espos-upload-"))return true;
        if(count==maximumEntries){truncated=true;return false;}
        std::array<char,192> child{};const auto length=std::snprintf(child.data(),child.size(),"%s%s%.*s",relative.data(),relative[0]?"/":"",static_cast<int>(name.size()),name.data());
        if(length<0||static_cast<std::size_t>(length)>=child.size()){truncated=true;return true;}
        std::array<char,256> full{};struct stat details{};if(filePath(child.data(),false,false,full,details)!=200)return true;
        if(!directoryMode(details.st_mode)&&!regularMode(details.st_mode))return true;
        if(count++)if(!(result=out.write(",")))return false;
        if(!(result=out.write("{\"name\":"))||!(result=quoted(out,name))||!(result=out.write(",\"path\":"))||!(result=quoted(out,child.data())))return false;
        char tail[112];std::snprintf(tail,sizeof(tail),",\"directory\":%s,\"size\":%llu}",directoryMode(details.st_mode)?"true":"false",static_cast<unsigned long long>(directoryMode(details.st_mode)?0:details.st_size));
        result=out.write(tail);return static_cast<bool>(result);
    };
#ifdef ESP_PLATFORM
    auto* directory=::opendir(path.data());if(!directory)return fileError(out,503);
    result=out.write("{\"entries\":[");if(result)while(const auto* item=::readdir(directory))if(!entry(item->d_name))break;
    ::closedir(directory);
#else
    std::error_code error;std::filesystem::directory_iterator directory(path.data(),error),end;
    if(error)return fileError(out,503);
    result=out.write("{\"entries\":[");
    while(result&&directory!=end){const auto name=directory->path().filename().string();if(!entry(name))break;directory.increment(error);if(error){truncated=true;break;}}
#endif
    if(!result)return result;
    return out.write(truncated?"],\"truncated\":true}":"],\"truncated\":false}");
}
bool flushFile(std::FILE* file)noexcept {
    if(std::fflush(file))return false;
#ifdef _WIN32
    return ::_commit(::_fileno(file))==0;
#else
    return ::fsync(::fileno(file))==0;
#endif
}
std::FILE* exclusiveFile(const char* path)noexcept {
#ifdef _WIN32
    int descriptor=-1;const auto error=::_sopen_s(&descriptor,path,_O_WRONLY|_O_CREAT|_O_EXCL|_O_BINARY,_SH_DENYRW,_S_IREAD|_S_IWRITE);
    if(error){errno=error;return nullptr;}
    auto* file=::_fdopen(descriptor,"wb");if(!file){const int error=errno;::_close(descriptor);std::remove(path);errno=error;}return file;
#else
    const int descriptor=::open(path,O_WRONLY|O_CREAT|O_EXCL,0600);if(descriptor<0)return nullptr;
    auto* file=::fdopen(descriptor,"wb");if(!file){const int error=errno;::close(descriptor);std::remove(path);errno=error;}return file;
#endif
}
http::Result uploadFile(const char* path,http::Bytes body,http::Responder& out)noexcept {
    if(body.size()>65536)return response(out,413,"{\"error\":\"file exceeds transfer limit\"}");
    const std::string_view destination(path);const auto slash=destination.find_last_of('/');
    if(slash==destination.npos)return fileError(out,400);
    std::array<char,256> temporary{},backup{};std::FILE* file=nullptr;
    for(unsigned attempt=0;attempt<16&&!file;++attempt) {
        const auto length=std::snprintf(temporary.data(),temporary.size(),"%.*s/.espos-upload-%llu-%lu.tmp",static_cast<int>(slash),destination.data(),static_cast<unsigned long long>(now()),++uploadSequence);
        if(length<0||static_cast<std::size_t>(length)+4>=temporary.size())return fileError(out,400);
        std::copy_n(temporary.data(),static_cast<std::size_t>(length),backup.data());
        std::memcpy(backup.data()+length,".bak",5);
        struct stat old{};if(pathStatus(backup.data(),old)!=404)continue;
        file=exclusiveFile(temporary.data());
        if(!file&&errno!=EEXIST)return fileError(out,503);
    }
    if(!file)return response(out,409,"{\"error\":\"upload staging busy\"}");
    const bool written=(body.empty()||std::fwrite(body.data(),1,body.size(),file)==body.size())&&flushFile(file);
    const bool closed=std::fclose(file)==0;
    if(!written||!closed){std::remove(temporary.data());return fileError(out,503);}
    if(std::rename(temporary.data(),path)==0)return response(out,200,"{\"saved\":true}");
    // FAT rename does not replace an existing destination. Keep a same-volume
    // backup until publication succeeds and restore it on ordinary I/O failure.
    struct stat old{};if(pathStatus(path,old)!=200||!regularMode(old.st_mode)||std::rename(path,backup.data())){std::remove(temporary.data());return fileError(out,503);}
    if(std::rename(temporary.data(),path)) {
        const bool restored=std::rename(backup.data(),path)==0;std::remove(temporary.data());
        return response(out,503,restored?"{\"error\":\"upload failed; original restored\"}":"{\"error\":\"upload failed; original retained in .espos-upload backup\"}");
    }
    std::remove(backup.data());return response(out,200,"{\"saved\":true}");
}
http::Result filesRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {
    std::lock_guard lock(fileManagement);
    std::array<char,192> relative{};if(!query(req.query,"path",relative.data(),relative.size())||!relative[0])return fileError(out,400);
    std::array<char,256> path{};struct stat info{};const auto checked=filePath(relative.data(),false,req.method==http::Method::Put,path,info);
    if(checked!=200)return fileError(out,checked);
    if(info.st_mode&&!regularMode(info.st_mode))return fileError(out,400);
    if(req.method==http::Method::Put)return uploadFile(path.data(),req.body,out);
    if(req.method==http::Method::Delete){if(std::remove(path.data()))return fileError(out,503);return response(out,200,"{\"deleted\":true}");}
    if(req.method!=http::Method::Get)return response(out,405,"{\"error\":\"method unavailable\"}");
    auto* file=std::fopen(path.data(),"rb");if(!file)return fileError(out,404);
    if(std::fseek(file,0,SEEK_END)){std::fclose(file);return fileError(out,503);}const auto size=std::ftell(file);std::rewind(file);
    if(size<0||size>65536){std::fclose(file);return response(out,413,"{\"error\":\"file exceeds transfer limit\"}");}
    (void)out.contentType("application/octet-stream");std::array<std::uint8_t,1024> bytes{};http::Result result;
    for(;;){const auto count=std::fread(bytes.data(),1,bytes.size(),file);if(count){result=out.write({bytes.data(),count});if(!result)break;}if(count<bytes.size()){if(std::ferror(file))result={http::Error::Backend};break;}}
    std::fclose(file);return result;
}
bool managementJson(std::string_view body)noexcept {
    if(body.size()>512)return false;
    unsigned depth=0;bool quoted=false,escape=false;
    for(char c:body){if(quoted){if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')quoted=false;}
        else if(c=='"')quoted=true;else if(c=='{'||c=='['){if(++depth>4)return false;}else if(c=='}'||c==']'){if(!depth)return false;--depth;}}
    return !depth&&!quoted;
}
bool jobId(const Json& value,std::uint64_t& id)noexcept {
    if(value.is_string()) {const auto& text=value.get_ref<const Json::string_t&>();if(text.empty()||text.size()>20)return false;
        const auto parsed=std::from_chars(text.data(),text.data()+text.size(),id);return parsed.ec==std::errc{}&&parsed.ptr==text.data()+text.size()&&id;}
    if(!value.is_number_unsigned())return false;
    id=value.get<std::uint64_t>();return id&&id<=9007199254740991ULL;
}
http::Result schedulerRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {
    if(req.method==http::Method::Post) {
        const std::string_view body(reinterpret_cast<const char*>(req.body.data()),req.body.size());
        if(!managementJson(body))return response(out,400,"{\"error\":\"bounded scheduler JSON required\"}");
        const auto command=Json::parse(body.begin(),body.end(),nullptr,false);std::uint64_t id{};
        if(!command.is_object()||command.size()!=3||!command.contains("kind")||command["kind"]!="cron"||!command.contains("action")||!command["action"].is_string()||!command.contains("id")||!jobId(command["id"],id))return response(out,400,"{\"error\":\"kind cron, valid id and action required\"}");
        const auto& action=command["action"].get_ref<const Json::string_t&>();esp_err_t result=ESP_ERR_INVALID_ARG;
        if(action=="pause")result=cron::Scheduler::instance().pause(id);else if(action=="resume")result=cron::Scheduler::instance().resume(id);else if(action=="stop")result=cron::Scheduler::instance().stop(id);
        else return response(out,400,"{\"error\":\"action must be pause, resume or stop\"}");
        if(result!=ESP_OK)return response(out,result==ESP_ERR_NOT_FOUND?404:result==ESP_ERR_INVALID_STATE?409:503,"{\"error\":\"scheduler command rejected\"}");
        return response(out,200,"{\"accepted\":true}");
    }
    if(req.method!=http::Method::Get)return response(out,405,"{\"error\":\"method unavailable\"}");
    constexpr std::size_t maximumRecords=16;bool truncated=false;http::Result result=out.write("{\"tasks\":[");if(!result)return result;
#if ESPOS_HTTP_HAS_TASK_SCHEDULER
    std::array<TaskInfo,maximumRecords> tasks{};const auto taskCount=TaskScheduler::instance().snapshot(tasks.data(),tasks.size());truncated=taskCount>tasks.size();
    for(std::size_t index=0;index<std::min(taskCount,tasks.size());++index) {
        const auto& task=tasks[index];if(index&&!(result=out.write(",")))return result;
        char head[96];std::snprintf(head,sizeof(head),"{\"id\":\"%llu\",\"name\":",static_cast<unsigned long long>(task.id));
        if(!(result=out.write(head))||!(result=quoted(out,{task.name,strnlen(task.name,sizeof(task.name))})))return result;
        constexpr const char* states[]={"running","stop_requested","completed"};const auto state=static_cast<unsigned>(task.state);
        char tail[256];std::snprintf(tail,sizeof(tail),",\"state\":\"%s\",\"stack_bytes\":%u,\"priority\":%u,\"core\":%d,\"period_ticks\":%llu,\"executions\":\"%llu\"}",
            state<std::size(states)?states[state]:"unknown",static_cast<unsigned>(task.stack_bytes),static_cast<unsigned>(task.priority),static_cast<int>(task.core),static_cast<unsigned long long>(task.period),static_cast<unsigned long long>(task.executions));
        if(!(result=out.write(tail)))return result;
    }
#endif
    if(!(result=out.write("],\"jobs\":[")))return result;
    std::array<cron::JobInfo,maximumRecords> jobs{};auto& scheduler=cron::Scheduler::instance();const auto jobCount=scheduler.snapshot(jobs.data(),jobs.size());truncated=truncated||jobCount>jobs.size();
    for(std::size_t index=0;index<std::min(jobCount,jobs.size());++index) {
        const auto& job=jobs[index];if(index&&!(result=out.write(",")))return result;
        char head[96];std::snprintf(head,sizeof(head),"{\"id\":\"%llu\",\"name\":",static_cast<unsigned long long>(job.id));
        if(!(result=out.write(head))||!(result=quoted(out,{job.name,strnlen(job.name,sizeof(job.name))})))return result;
        constexpr const char* states[]={"scheduled","queued","running","paused","stopped"};const auto state=static_cast<unsigned>(job.state);
        constexpr const char* kinds[]={"interval","weekly","monthly"};const auto kind=static_cast<unsigned>(job.schedule.kind);
        char tail[768];std::snprintf(tail,sizeof(tail),",\"state\":\"%s\",\"runs\":\"%llu\",\"skipped_runs\":\"%llu\",\"next_due_us\":\"%llu\",\"next_due_utc\":%lld,\"callback_running\":%s,\"awaiting_clock\":%s,\"last_error\":%d,\"schedule\":{\"kind\":\"%s\",\"interval_us\":\"%llu\",\"every\":%u,\"weekday\":%u,\"day_of_month\":%u,\"hour\":%u,\"minute\":%u,\"second\":%u}}",
            state<std::size(states)?states[state]:"unknown",static_cast<unsigned long long>(job.runs),static_cast<unsigned long long>(job.skipped_runs),static_cast<unsigned long long>(job.next_due_us),static_cast<long long>(job.next_due_utc),job.callback_running?"true":"false",job.awaiting_clock?"true":"false",job.last_error,
            kind<std::size(kinds)?kinds[kind]:"unknown",static_cast<unsigned long long>(job.schedule.interval_us),static_cast<unsigned>(job.schedule.every),static_cast<unsigned>(job.schedule.weekday),static_cast<unsigned>(job.schedule.day_of_month),static_cast<unsigned>(job.schedule.hour),static_cast<unsigned>(job.schedule.minute),static_cast<unsigned>(job.schedule.second));
        if(!(result=out.write(tail)))return result;
    }
    const auto service=scheduler.service_info();char tail[256];std::snprintf(tail,sizeof(tail),"],\"truncated\":%s,\"cron\":{\"started\":%s,\"core\":%d,\"priority\":%u,\"workers\":%u,\"capacity\":%zu}}",truncated?"true":"false",service.started?"true":"false",static_cast<int>(service.observed_core),static_cast<unsigned>(service.observed_priority),service.workers,service.capacity);
    return out.write(tail);
}
http::Result crashRoute(void*,const http::RequestView&,http::Responder& out)noexcept {
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
    std::size_t size{};if(diagnostics::coreDumpSize(size)!=diagnostics::Result::Ok)return response(out,404,"{\"error\":\"no crash report\"}");
    if(size>65536)return response(out,413,"{\"error\":\"crash report exceeds transfer limit\"}");
    (void)out.contentType("application/octet-stream");std::array<std::uint8_t,1024> bytes{};
    for(std::size_t offset=0;offset<size;){const auto count=std::min(size-offset,bytes.size());if(diagnostics::readCoreDump(offset,bytes.data(),count)!=diagnostics::Result::Ok)return {http::Error::Backend};const auto result=out.write({bytes.data(),count});if(!result)return result;offset+=count;}return {};
#else
    return response(out,404,"{\"error\":\"diagnostics unavailable\"}");
#endif
}
http::Result updateRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {const auto result=requestUpdate({reinterpret_cast<const char*>(req.body.data()),req.body.size()});return response(out,result==ESP_OK?202:409,result==ESP_OK?"{\"accepted\":true}":"{\"error\":\"update rejected; check signing, URL and update status\"}");}
http::Result rebootRoute(void*,const http::RequestView&,http::Responder& out)noexcept {rebootAt=now()+500;return response(out,202,"{\"rebooting\":true}");}
http::Result stateRoute(void*,const http::RequestView& req,http::Responder& out)noexcept {
#if ESPOS_SERVICE_APP_STATE_ENABLED
    std::array<char,state::maximum_key_bytes+1> key{};if(!query(req.query,"key",key.data(),key.size()))return response(out,400,"{}");
    const auto accepted=state::instance().publish(key.data(),{reinterpret_cast<const char*>(req.body.data()),req.body.size()});return response(out,accepted?200:400,accepted?"{\"accepted\":true}":"{\"error\":\"state rejected\"}");
#else
    (void)req;return response(out,503,"{}");
#endif
}
#endif

void worker(void*)noexcept {
    workerEntered=true;[[maybe_unused]] std::uint64_t lastState=0,lastPump=0;
    for(;;) {
        std::uint32_t active;
        {std::lock_guard lock(control);active=live.load();executing=active;}
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
        if(active&bit(Service::Diagnostics)){diagnostics::poll();if(ESPOS_DIAGNOSTICS_WATCHDOG_TIMEOUT_MS)(void)diagnostics::feedWatchdog();}
#endif
#if ESPOS_SERVICE_APP_STATE_ENABLED
        if(active&bit(Service::AppState))sendCommands();
        if(active&bit(Service::AppState) && now()-lastState>=1000) {
            lastState=now();char value[32]{};
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
            const auto health=diagnostics::snapshot();std::snprintf(value,sizeof(value),"%zu",health.freeHeap);(void)state::instance().publish("system/free_heap",value);
            std::snprintf(value,sizeof(value),"%zu",health.freePsram);(void)state::instance().publish("system/free_psram",value);
#endif
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
            const auto update=ota::status();const auto percent=update.totalBytes?std::min<std::size_t>(100,update.bytesRead*100/update.totalBytes):0;
            std::snprintf(value,sizeof(value),"%zu",percent);(void)state::instance().publish("system/ota/progress",value);
#endif
            std::snprintf(value,sizeof(value),"%llu",static_cast<unsigned long long>(now()));(void)state::instance().publish("system/uptime_ms",value);
        }
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED && defined(ESPOS_CONFIGURED_MQTT)
        if((active&bit(Service::Outbox)) && now()-lastPump>=ESPOS_OUTBOX_RETRY_MS){
            lastPump=now();OutboxBorrow borrow;
            if(borrow.acquired){const auto result=persistent.pump(mqtt_startup::configured_mqtt_agent());
                if(result.error==mqtt_outbox::Error::CompletionOverflow)mqtt_startup::request_reload();}
        }
#endif
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
        if(active&bit(Service::Ota)){ota::poll();if(ESPOS_OTA_AUTO_REBOOT&&ota::status().state==ota::State::ReadyToReboot && !rebootAt.load())rebootAt=now()+500;}
#endif
        executing=0;
        if(const auto deadline=rebootAt.load();deadline && now()>=deadline)esp_restart();
        ulTaskNotifyTake(pdTRUE,active||rebootAt.load()?(pdMS_TO_TICKS(20)?pdMS_TO_TICKS(20):1):portMAX_DELAY);
    }
}
esp_err_t activate(Service service)noexcept {
    std::lock_guard lock(control);
    if(!workerTask.load()){const auto task=xTaskCreateStaticPinnedToCore(worker,"espos_services",sizeof(workerStack),nullptr,tskIDLE_PRIORITY+1,workerStack,&workerControl,0);if(!task)return ESP_ERR_NO_MEM;workerTask=task;}
    live.fetch_or(bit(service));xTaskNotifyGive(workerTask.load());return ESP_OK;
}
esp_err_t quiesce(Service service,std::uint32_t timeout=5000)noexcept {
    {std::lock_guard lock(control);live.fetch_and(~bit(service));}
    const auto deadline=now()+timeout;while(executing.load()&bit(service)){if(now()>=deadline)return ESP_ERR_TIMEOUT;vTaskDelay(1);}return ESP_OK;
}
}

void configure(startup::Features& f)noexcept {
    f.settings=ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED;f.diagnostics=ESPOS_SERVICE_DIAGNOSTICS_ENABLED;
    f.app_state=ESPOS_SERVICE_APP_STATE_ENABLED;f.mdns=ESPOS_SERVICE_MDNS_SERVICE_ENABLED;
    f.http=ESPOS_SERVICE_HTTP_SERVICE_ENABLED;f.ota=ESPOS_SERVICE_OTA_MANAGER_ENABLED;f.outbox=ESPOS_SERVICE_MQTT_OUTBOX_ENABLED;
}
esp_err_t start(Service service)noexcept {
    esp_err_t result=ESP_ERR_NOT_SUPPORTED;
    switch(service) {
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED
    case Service::Settings:{settings::Config config;config.partition=ESPOS_SETTINGS_PARTITION;config.settingsNamespace=ESPOS_SETTINGS_NAMESPACE;config.requireEncrypted=ESPOS_SETTINGS_REQUIRE_ENCRYPTION;result=settings::begin(config)==settings::Result::Ok?ESP_OK:ESP_FAIL;break;}
#endif
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
    case Service::Diagnostics:{diagnostics::Config config;config.sampleIntervalMs=ESPOS_DIAGNOSTICS_INTERVAL_MS;config.watchdog=ESPOS_DIAGNOSTICS_WATCHDOG_TIMEOUT_MS?diagnostics::WatchdogPolicy::User:diagnostics::WatchdogPolicy::Observe;result=diagnostics::begin(config)==diagnostics::Result::Ok?ESP_OK:ESP_FAIL;break;}
#endif
#if ESPOS_SERVICE_APP_STATE_ENABLED
    case Service::AppState:result=state::instance().begin(ESPOS_STATE_QUEUE_CAPACITY)?ESP_OK:ESP_ERR_NO_MEM;if(result==ESP_OK)state::instance().setCommandSink(stateCommand);break;
#endif
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
    case Service::Ota:{ota::Config config;config.caCertificate=ESPOS_OTA_CA_PEM[0]?ESPOS_OTA_CA_PEM:nullptr;config.requireSigned=ESPOS_OTA_REQUIRE_SIGNED;result=ota::begin(config)==ota::Result::Ok?ESP_OK:ESP_FAIL;break;}
#endif
#if ESPOS_SERVICE_MDNS_SERVICE_ENABLED
    case Service::Mdns:{
#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
        const mdns::Advertisement advertisement{ESPOS_HTTP_TLS?"_https":"_http","_tcp",ESPOS_HTTP_PORT,{}};
        result=discovery.start({ESPOS_MDNS_HOSTNAME,ESPOS_MDNS_INSTANCE},{&advertisement,1})?ESP_OK:ESP_FAIL;
#else
        result=discovery.start({ESPOS_MDNS_HOSTNAME,ESPOS_MDNS_INSTANCE})?ESP_OK:ESP_FAIL;
#endif
        break;}
#endif
#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
    case Service::Http:{http::ServerConfig config;config.port=ESPOS_HTTP_PORT;config.tls=ESPOS_HTTP_TLS;config.certificatePem=ESPOS_HTTP_SERVER_CERT_PEM;config.privateKeyPem=ESPOS_HTTP_PRIVATE_KEY_PEM;config.adminToken=ESPOS_HTTP_TOKEN;config.maximumRequestBytes=65536;
        const std::array<http::Route,13> routes{{{"/api/status",http::Method::Get,statusRoute},{"/api/settings",http::Method::Get,settingsRoute},{"/api/settings",http::Method::Put,settingsRoute},{"/api/files/list",http::Method::Get,fileListRoute},{"/api/files",http::Method::Get,filesRoute},{"/api/files",http::Method::Put,filesRoute},{"/api/files",http::Method::Delete,filesRoute},{"/api/scheduler",http::Method::Get,schedulerRoute},{"/api/scheduler",http::Method::Post,schedulerRoute},{"/api/crash",http::Method::Get,crashRoute},{"/api/update",http::Method::Post,updateRoute},{"/api/reboot",http::Method::Post,rebootRoute},{"/api/state",http::Method::Put,stateRoute}}};
        result=admin.start(config,routes)?ESP_OK:ESP_FAIL;break;}
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    case Service::Outbox:{if(::mkdir(ESPOS_OUTBOX_DIRECTORY,0775)!=0 && errno!=EEXIST)return ESP_FAIL;mqtt_outbox::Config config;config.directory=ESPOS_OUTBOX_DIRECTORY;config.maxStorageBytes=ESPOS_OUTBOX_MAX_BYTES;config.maxRecords=ESPOS_OUTBOX_MAX_RECORDS;result=persistent.open(config)?ESP_OK:ESP_FAIL;if(result==ESP_OK)outboxAvailable=true;break;}
#endif
    default:break;
    }
    if(result!=ESP_OK)return result;
    result=activate(service);
    if(result==ESP_OK)ESP_LOGI(tag,"ESP_OS_SERVICE_STARTED: %s",startup::StartupPlan::name(service));
    return result;
}
esp_err_t poll(Service service)noexcept {return workerEntered.load()&&(live.load()&bit(service))?ESP_OK:ESP_ERR_NOT_FINISHED;}
esp_err_t stop(Service service)noexcept {
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    if(service==Service::Outbox)outboxAvailable=false;
#endif
    const auto result=quiesce(service);if(result!=ESP_OK)return result;
    switch(service) {
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED
    case Service::Settings:settings::stop();break;
#endif
#if ESPOS_SERVICE_DIAGNOSTICS_ENABLED
    case Service::Diagnostics:diagnostics::stop();break;
#endif
#if ESPOS_SERVICE_APP_STATE_ENABLED
    case Service::AppState:state::instance().setCommandSink(nullptr);state::instance().stop();{std::lock_guard lock(control);commandCount=commandHead=0;}break;
#endif
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
    case Service::Ota:return ota::stop(5000)==ota::Result::Ok?ESP_OK:ESP_ERR_TIMEOUT;
#endif
#if ESPOS_SERVICE_MDNS_SERVICE_ENABLED
    case Service::Mdns:discovery.stop();break;
#endif
#if ESPOS_SERVICE_HTTP_SERVICE_ENABLED
    case Service::Http:return admin.stop()?ESP_OK:ESP_FAIL;
#endif
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    case Service::Outbox:{const auto deadline=now()+5000;while(outboxReaders.load()){if(now()>=deadline)return ESP_ERR_TIMEOUT;vTaskDelay(1);}persistent.close();break;}
#endif
    default:break;
    }
    return ESP_OK;
}
void applicationReady()noexcept {applicationIsReady=true;
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
    if(ota::status().pendingValidation && ota::markApplicationHealthy()!=ota::Result::Ok)ESP_LOGW(tag,"OTA health confirmation failed; rollback remains armed");
#endif
}
void applicationStopping()noexcept {applicationIsReady=false;}
void mqttMessage(const mqtt::Message& message)noexcept {
#if ESPOS_SERVICE_APP_STATE_ENABLED && defined(ESPOS_CONFIGURED_MQTT)
    if(live.load()&bit(Service::AppState))(void)state::instance().publish(message.topic,{reinterpret_cast<const char*>(message.payload.data()),message.payload.size()},state::Origin::Remote);
#else
    (void)message;
#endif
}
void mqttCompletion(const mqtt_agent::Completion& completion)noexcept {
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    OutboxBorrow borrow;if(borrow.acquired)persistent.observeCompletion(completion);
#else
    (void)completion;
#endif
}
void mqttRetired()noexcept {
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    OutboxBorrow borrow;if(borrow.acquired)persistent.resetAgent();
#endif
}
void mqttConfiguration(mqtt_startup::Settings& config)noexcept {
#if ESPOS_SERVICE_RUNTIME_SETTINGS_ENABLED && defined(ESPOS_CONFIGURED_MQTT)
    struct Strings {std::array<char,254> host{},server{};std::array<char,129> id{},user{};std::array<char,1025> password{};};
    static Strings strings;
    auto selected=config;
    auto copy=[](auto& out,std::string_view input){if(input.size()>=out.size())return false;out={};std::copy(input.begin(),input.end(),out.begin());return true;};
    (void)copy(strings.host,config.host);(void)copy(strings.server,config.server_name);(void)copy(strings.id,config.client_id);(void)copy(strings.user,config.username);(void)copy(strings.password,config.password);
    Json document;settings::Result outcome;
    if(readDocument("mqtt",false,document,&outcome)) {
        if(!mqttDocument(document,false)){runtimeConfigurationError=ESP_ERR_INVALID_RESPONSE;return;}
        if(!textField(document,"broker",strings.host.data(),strings.host.size())||!textField(document,"server_name",strings.server.data(),strings.server.size())||!textField(document,"client_id",strings.id.data(),strings.id.size())){runtimeConfigurationError=ESP_ERR_INVALID_RESPONSE;return;}
        if(document.contains("broker")&&!document.contains("server_name"))strings.server=strings.host;
        if(const auto field=document.find("port");field!=document.end())selected.port=field->get<std::uint16_t>();
        if(const auto field=document.find("tls");field!=document.end())selected.tls=field->get<bool>();
        if(const auto field=document.find("allow_plaintext_credentials");field!=document.end())selected.allow_plaintext_credentials=field->get<bool>();
    } else if(outcome!=settings::Result::NotFound){runtimeConfigurationError=ESP_ERR_INVALID_RESPONSE;return;}
    if(readDocument("mqtt_auth",true,document,&outcome)) {
        if(!mqttDocument(document,true)||!textField(document,"username",strings.user.data(),strings.user.size())||!textField(document,"password",strings.password.data(),strings.password.size(),true)){runtimeConfigurationError=ESP_ERR_INVALID_RESPONSE;return;}
    } else if(outcome!=settings::Result::NotFound){runtimeConfigurationError=ESP_ERR_INVALID_RESPONSE;return;}
    if((strings.password[0]&&!strings.user[0])||(!selected.tls&&(strings.user[0]||strings.password[0])&&!selected.allow_plaintext_credentials)){runtimeConfigurationError=ESP_ERR_INVALID_ARG;return;}
    selected.host=strings.host.data();selected.server_name=strings.server.data();selected.client_id=strings.id.data();selected.username=strings.user.data();selected.password=strings.password.data();
    config=selected;runtimeConfigurationError=ESP_OK;
#else
    (void)config;
#endif
}
esp_err_t requestUpdate(std::string_view url)noexcept {
#if ESPOS_SERVICE_OTA_MANAGER_ENABLED
    if(!(live.load()&bit(Service::Ota))||!applicationIsReady.load())return ESP_ERR_INVALID_STATE;
    if(url.empty())url=ESPOS_OTA_URL;
    if(url.empty()||url.size()>1023||url.find('\0')!=url.npos)return ESP_ERR_INVALID_ARG;
    std::array<char,1024> copy{};std::copy(url.begin(),url.end(),copy.begin());return ota::request({copy.data(),nullptr})==ota::Result::Ok?ESP_OK:ESP_FAIL;
#else
    (void)url;return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t enqueue(std::string_view topic,const void* bytes,std::size_t length,bool retain)noexcept {
#if ESPOS_SERVICE_MQTT_OUTBOX_ENABLED
    if(length&&!bytes)return ESP_ERR_INVALID_ARG;
    OutboxBorrow borrow;if(!borrow.acquired)return ESP_ERR_INVALID_STATE;
    return persistent.enqueue(topic,{static_cast<const std::uint8_t*>(bytes),length},retain)?ESP_OK:ESP_FAIL;
#else
    (void)topic;(void)bytes;(void)length;(void)retain;return ESP_ERR_NOT_SUPPORTED;
#endif
}
}

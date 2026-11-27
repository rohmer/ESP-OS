#include <FatFilesystem.h>
#include "esp_partition.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

using namespace espos::fat;
namespace {
std::size_t checks=0;
#define CHECK(value) do { ++checks; if(!(value)) { std::fprintf(stderr,"FAT SDK-contract check failed at %d: %s\n",__LINE__,#value);std::abort(); } } while(false)
static_assert(!std::is_copy_constructible_v<Volume>);
static_assert(!std::is_move_constructible_v<Volume>);
static_assert(sizeof(Volume)<=96,"Volume metadata must stay bounded without an owned heap");
struct NativeMount {
    bool active{false},mounted{false},cardRecycled{false};
    Backend backend{Backend::None};
    std::string path,label;
    wl_handle_t wl{WL_INVALID_HANDLE};
    sdmmc_card_t* card{nullptr};
};
struct Sdk {
    std::array<NativeMount,16> mounts{};
    std::array<bool,32> wl{};
    std::vector<std::string> calls;
    std::string lastPath,lastLabel;
    esp_vfs_fat_mount_config_t lastConfig{};
    const sdmmc_host_t* lastHost{nullptr};
    const void* lastSlot{nullptr};
    esp_err_t mountResult{ESP_OK},unmountResult{ESP_OK},formatResult{ESP_OK},infoResult{ESP_OK},wlResult{ESP_OK};
    bool failedMountLeavesWl{false},formatRecycles{false},successWithoutHandle{false};
    std::uint64_t total{0x123456789abcdef0ULL},free{0x123456789abcULL};
    unsigned serial{0};
    unsigned partitionLookups{0};
    bool partitionExists{true},partitionIsFat{true};
    esp_partition_t partition{};
    std::size_t count(std::string_view name) const {
        return static_cast<std::size_t>(std::count(calls.begin(),calls.end(),name));
    }
    NativeMount* find(const char* path) {
        for(auto& mount:mounts) if(mount.active&&mount.path==path) return &mount;
        return nullptr;
    }
    NativeMount* empty() {
        for(auto& mount:mounts) if(!mount.active) return &mount;
        CHECK(false);return nullptr;
    }
    wl_handle_t allocateWl() {
        for(std::size_t i=1;i<wl.size();++i) if(!wl[i]) { wl[i]=true;return static_cast<wl_handle_t>(i); }
        CHECK(false);return WL_INVALID_HANDLE;
    }
    void drop(NativeMount& mount) {
        if(mount.wl!=WL_INVALID_HANDLE) wl[static_cast<std::size_t>(mount.wl)]=false;
        if(mount.card&&!mount.cardRecycled) delete mount.card;
        mount={};
    }
    void clean() {
        for(auto& mount:mounts) CHECK(!mount.active);
        for(bool active:wl) CHECK(!active);
    }
    void reset() {
        clean();calls.clear();lastPath.clear();lastLabel.clear();lastConfig={};lastHost=nullptr;lastSlot=nullptr;
        mountResult=unmountResult=formatResult=infoResult=wlResult=ESP_OK;
        failedMountLeavesWl=formatRecycles=successWithoutHandle=false;
        partitionLookups=0;partitionExists=partitionIsFat=true;partition={};
    }
    void capture(const char* operation,const char* path,const char* label,const esp_vfs_fat_mount_config_t* config) {
        calls.emplace_back(operation);lastPath=path;lastLabel=label?label:"";lastConfig=*config;
    }
} sdk;
esp_err_t mountCard(const char* operation,Backend backend,const char* path,const sdmmc_host_t* host,const void* slot,
                    const esp_vfs_fat_mount_config_t* config,sdmmc_card_t** card) {
    sdk.capture(operation,path,nullptr,config);sdk.lastHost=host;sdk.lastSlot=slot;
    if(sdk.mountResult!=ESP_OK) return sdk.mountResult;
    if(sdk.successWithoutHandle) return ESP_OK;
    auto* mount=sdk.empty();mount->active=mount->mounted=true;mount->backend=backend;mount->path=path;
    mount->card=new sdmmc_card_t{++sdk.serial};*card=mount->card;
    return ESP_OK;
}
}
extern "C" {
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type,esp_partition_subtype_t subtype,const char* label) {
    ++sdk.partitionLookups;
    CHECK(type==ESP_PARTITION_TYPE_DATA&&subtype==ESP_PARTITION_SUBTYPE_DATA_FAT);
    CHECK(label&&std::strlen(label)<=MaximumPartitionLabelBytes);
    if(!sdk.partitionExists||!sdk.partitionIsFat) return nullptr;
    std::memcpy(sdk.partition.label,label,std::strlen(label)+1);
    return &sdk.partition;
}
esp_err_t wl_unmount(wl_handle_t handle) {
    sdk.calls.emplace_back("wl_unmount");
    CHECK(handle>0&&static_cast<std::size_t>(handle)<sdk.wl.size());
    CHECK(sdk.wl[static_cast<std::size_t>(handle)]);
    sdk.wl[static_cast<std::size_t>(handle)]=false;
    return sdk.wlResult;
}
esp_err_t esp_vfs_fat_spiflash_mount_rw_wl(const char* path,const char* label,const esp_vfs_fat_mount_config_t* config,wl_handle_t* handle) {
    sdk.capture("mountFlash",path,label,config);
    if(sdk.mountResult!=ESP_OK) {
        if(sdk.failedMountLeavesWl) *handle=sdk.allocateWl();
        return sdk.mountResult;
    }
    if(sdk.successWithoutHandle) return ESP_OK;
    auto* mount=sdk.empty();mount->active=mount->mounted=true;mount->backend=Backend::Flash;
    mount->path=path;mount->label=label;mount->wl=sdk.allocateWl();*handle=mount->wl;
    return ESP_OK;
}
esp_err_t esp_vfs_fat_spiflash_unmount_rw_wl(const char* path,wl_handle_t handle) {
    sdk.calls.emplace_back("unmountFlash");
    auto* mount=sdk.find(path);
    // A format remount failure may already have recycled the context/handle.
    if(!mount) return ESP_ERR_INVALID_STATE;
    CHECK(mount->backend==Backend::Flash&&mount->wl==handle);
    sdk.drop(*mount);return sdk.unmountResult;
}
esp_err_t esp_vfs_fat_spiflash_mount_ro(const char* path,const char* label,const esp_vfs_fat_mount_config_t* config) {
    sdk.capture("mountReadOnly",path,label,config);
    CHECK(!config->format_if_mount_failed);
    if(sdk.mountResult!=ESP_OK) return sdk.mountResult;
    auto* mount=sdk.empty();mount->active=mount->mounted=true;mount->backend=Backend::FlashReadOnly;
    mount->path=path;mount->label=label;return ESP_OK;
}
esp_err_t esp_vfs_fat_spiflash_unmount_ro(const char* path,const char* label) {
    sdk.calls.emplace_back("unmountReadOnly");
    auto* mount=sdk.find(path);CHECK(mount&&mount->backend==Backend::FlashReadOnly&&mount->label==label);
    sdk.drop(*mount);return sdk.unmountResult;
}
esp_err_t esp_vfs_fat_spiflash_format_rw_wl(const char* path,const char* label) {
    sdk.calls.emplace_back("formatFlash");auto* mount=sdk.find(path);
    CHECK(mount&&mount->backend==Backend::Flash&&mount->label==label);
    if(sdk.formatRecycles) sdk.drop(*mount);
    return sdk.formatResult;
}
esp_err_t esp_vfs_fat_sdmmc_mount(const char* path,const sdmmc_host_t* host,const void* slot,
                                const esp_vfs_fat_mount_config_t* config,sdmmc_card_t** card) {
    return mountCard("mountSdmmc",Backend::Sdmmc,path,host,slot,config,card);
}
esp_err_t esp_vfs_fat_sdspi_mount(const char* path,const sdmmc_host_t* host,const sdspi_device_config_t* slot,
                                const esp_vfs_fat_mount_config_t* config,sdmmc_card_t** card) {
    return mountCard("mountSdspi",Backend::Sdspi,path,host,slot,config,card);
}
esp_err_t esp_vfs_fat_sdcard_unmount(const char* path,sdmmc_card_t* card) {
    sdk.calls.emplace_back("unmountSd");auto* mount=sdk.find(path);
    if(!mount) return ESP_ERR_INVALID_ARG;
    // Match pointer values only: never dereference an already-recycled SDKcard.
    CHECK(mount->card==card&&(mount->backend==Backend::Sdmmc||mount->backend==Backend::Sdspi));
    sdk.drop(*mount);return sdk.unmountResult;
}
esp_err_t esp_vfs_fat_sdcard_format(const char* path,sdmmc_card_t* card) {
    sdk.calls.emplace_back("formatSd");auto* mount=sdk.find(path);CHECK(mount&&mount->card==card);
    if(sdk.formatRecycles) {
        delete mount->card;mount->cardRecycled=true;mount->mounted=false;
        // SDK6.1 can retain its mountcontext while recycling card/VFS on error.
    } else if(sdk.formatResult!=ESP_OK) mount->mounted=false;
    return sdk.formatResult;
}
esp_err_t esp_vfs_fat_info(const char* path,std::uint64_t* total,std::uint64_t* free) {
    sdk.calls.emplace_back("space");
    auto* mount=sdk.find(path);
    if(!mount||!mount->mounted) return ESP_ERR_INVALID_STATE;
    *total=sdk.total;*free=sdk.free;
    return sdk.infoResult;
}
}

namespace {
void unmounted(const Volume& volume) {
    CHECK(!volume.mounted()&&volume.backend()==Backend::None&&volume.basePath().empty()&&volume.partitionLabel().empty()&&!volume.card());
}
void defaultsAndFlash() {
    sdk.reset();
    const auto config=defaultMountConfig();
    CHECK(!config.format_if_mount_failed&&config.max_files==5&&config.allocation_unit_size==0);
    CHECK(!config.disk_status_check_enable&&!config.use_one_fat);
    Volume volume;unmounted(volume);Usage output{10,20};
    CHECK(volume.space(output)==ESP_ERR_INVALID_STATE&&output.totalBytes==0&&output.freeBytes==0);
    CHECK(volume.format()==ESP_ERR_INVALID_STATE&&volume.unmount()==ESP_ERR_INVALID_STATE&&sdk.calls.empty());
    std::string path="/fat/nested",label="storage";
    CHECK(volume.mountFlash(path,label)==ESP_OK);
    CHECK(volume.mounted()&&volume.backend()==Backend::Flash&&volume.basePath()==path&&volume.partitionLabel()==label&&!volume.card());
    CHECK(sdk.lastPath==path&&sdk.lastLabel==label&&!sdk.lastConfig.format_if_mount_failed&&sdk.lastConfig.max_files==5);
    path.assign("mutated");label.assign("mutated");
    CHECK(volume.basePath()=="/fat/nested"&&volume.partitionLabel()=="storage");
    CHECK(volume.space(output)==ESP_OK&&output.totalBytes==sdk.total&&output.freeBytes==sdk.free);
    const auto before=sdk.calls.size();
    CHECK(volume.mountFlash("/second","other")==ESP_ERR_INVALID_STATE&&sdk.calls.size()==before);
    CHECK(volume.unmount()==ESP_OK);unmounted(volume);CHECK(sdk.count("unmountFlash")==1);
    sdk.clean();
}
void inputs() {
    sdk.reset();
    for(const auto& path:std::vector<std::string>{"","/","fat","/fat/","//fat","/a//b","/./fat","/a/../b","/a/.","/a/..",
            "/a\\b","/bad\npath",std::string("/a\0b",4),std::string("/")+std::string(13,'x'),std::string("/")+std::string(14,'x')}) {
        Volume volume;const auto before=sdk.calls.size();
        CHECK(volume.mountFlash(path,"storage")==ESP_ERR_INVALID_ARG);unmounted(volume);CHECK(sdk.calls.size()==before);
    }
    for(const auto& label:std::vector<std::string>{"",std::string(17,'x'),"bad\nlabel",std::string("a\0b",3)}) {
        Volume volume;CHECK(volume.mountFlash("/fat",label)==ESP_ERR_INVALID_ARG);unmounted(volume);
    }
    for(int count:std::array<int,4>{0,-1,std::numeric_limits<int>::min(),MAX_FDS+1}) {
        Volume volume;auto config=defaultMountConfig();config.max_files=count;
        CHECK(volume.mountFlash("/fat","storage",config)==ESP_ERR_INVALID_ARG);
        CHECK(volume.mountFlashReadOnly("/fat","storage",count)==ESP_ERR_INVALID_ARG);unmounted(volume);
    }
    for(auto path:std::array<std::string_view,4>{"/a..","/a.b/c","/a b","/123456789abc"}) {
        Volume volume;CHECK(volume.mountFlash(path,"1234567890123456")==ESP_OK);CHECK(volume.unmount()==ESP_OK);
    }
    Volume maximum;auto config=defaultMountConfig();config.max_files=MAX_FDS;config.format_if_mount_failed=true;
    config.allocation_unit_size=std::numeric_limits<std::size_t>::max();config.disk_status_check_enable=true;config.use_one_fat=true;
    CHECK(maximum.mountFlash("/fat","storage",config)==ESP_OK);
    CHECK(sdk.lastConfig.max_files==MAX_FDS&&sdk.lastConfig.format_if_mount_failed&&
        sdk.lastConfig.allocation_unit_size==config.allocation_unit_size&&sdk.lastConfig.disk_status_check_enable&&sdk.lastConfig.use_one_fat);
    CHECK(maximum.unmount()==ESP_OK);sdk.clean();
}
void mountFailureAndRetry() {
    sdk.reset();
    for(auto error:std::array<esp_err_t,5>{ESP_FAIL,ESP_ERR_NO_MEM,ESP_ERR_NOT_FOUND,ESP_ERR_INVALID_STATE,ESP_ERR_TIMEOUT}) {
        for(bool residual:{false,true}) {
            Volume volume;sdk.mountResult=error;sdk.failedMountLeavesWl=residual;
            const auto cleanup=sdk.count("wl_unmount");
            CHECK(volume.mountFlash("/fat","storage")==error);unmounted(volume);
            CHECK(sdk.count("wl_unmount")==cleanup+(residual?1:0));
            sdk.mountResult=ESP_OK;sdk.failedMountLeavesWl=false;
            CHECK(volume.mountFlash("/fat","storage")==ESP_OK);CHECK(volume.unmount()==ESP_OK);
        }
    }
    sdk.mountResult=ESP_FAIL;sdk.failedMountLeavesWl=true;sdk.wlResult=ESP_ERR_TIMEOUT;
    { Volume volume;CHECK(volume.mountFlash("/fat","storage")==ESP_FAIL);unmounted(volume); }
    sdk.mountResult=ESP_OK;sdk.failedMountLeavesWl=false;sdk.wlResult=ESP_OK;
    sdk.successWithoutHandle=true;
    { Volume volume;CHECK(volume.mountFlash("/fat","storage")==ESP_ERR_INVALID_STATE);unmounted(volume); }
    sdk.successWithoutHandle=false;sdk.clean();
    for(bool exists:{false,true}) {
        sdk.partitionExists=exists;sdk.partitionIsFat=false;
        Volume volume;const auto lookups=sdk.partitionLookups;
        const auto calls=sdk.calls.size();
        CHECK(volume.mountFlash("/fat",exists?"not_fat":"missing")==ESP_ERR_NOT_FOUND);
        CHECK(sdk.partitionLookups==lookups+1&&sdk.calls.size()==calls);unmounted(volume);
        sdk.partitionExists=sdk.partitionIsFat=true;
        CHECK(volume.mountFlash("/fat","storage")==ESP_OK);CHECK(volume.unmount()==ESP_OK);
    }
    sdk.clean();
}
void readOnly() {
    sdk.reset();
    {
        Volume volume;CHECK(volume.mountFlashReadOnly("/assets","assets",7)==ESP_OK);
        CHECK(volume.backend()==Backend::FlashReadOnly&&!volume.card()&&sdk.lastConfig.max_files==7&&!sdk.lastConfig.format_if_mount_failed);
        CHECK(sdk.count("mountFlash")==0&&sdk.count("wl_unmount")==0);
        const auto before=sdk.calls.size();CHECK(volume.format()==ESP_ERR_NOT_SUPPORTED&&sdk.calls.size()==before&&volume.mounted());
        Usage usage;CHECK(volume.space(usage)==ESP_OK);CHECK(volume.unmount()==ESP_OK);
        CHECK(sdk.count("unmountReadOnly")==1&&sdk.count("unmountFlash")==0);
    }
    sdk.mountResult=ESP_FAIL;
    { Volume volume;CHECK(volume.mountFlashReadOnly("/assets","assets")==ESP_FAIL);unmounted(volume); }
    sdk.mountResult=ESP_OK;sdk.clean();
}
void registry() {
    sdk.reset();
    {
        Volume first,samePath,sameLabel,different,nested;
        CHECK(first.mountFlash("/one","first")==ESP_OK);
        auto before=sdk.calls.size();
        CHECK(samePath.mountFlash("/one","second")==ESP_ERR_INVALID_STATE&&sdk.calls.size()==before);unmounted(samePath);
        CHECK(sameLabel.mountFlashReadOnly("/two","first")==ESP_ERR_INVALID_STATE&&sdk.calls.size()==before);unmounted(sameLabel);
        CHECK(different.mountFlashReadOnly("/two","second")==ESP_OK);
        CHECK(nested.mountFlash("/one/nested","third")==ESP_OK);
        CHECK(first.unmount()==ESP_OK);CHECK(sameLabel.mountFlash("/one","first")==ESP_OK);
    }
    sdk.clean();
    {
        std::array<Volume,FF_VOLUMES> volumes;
        for(std::size_t i=0;i<volumes.size();++i) CHECK(volumes[i].mountFlash("/p"+std::to_string(i),"part"+std::to_string(i))==ESP_OK);
        Volume full;const auto before=sdk.calls.size();
        CHECK(full.mountFlash("/extra","extra")==ESP_ERR_NO_MEM&&sdk.calls.size()==before);unmounted(full);
        CHECK(volumes[0].unmount()==ESP_OK);CHECK(full.mountFlash("/extra","extra")==ESP_OK);
    }
    sdk.clean();
}
void sdDispatchAndRegistry() {
    sdk.reset();
    sdmmc_host_t host{2,0};sdspi_device_config_t slot{2,12};
    {
        Volume volume;auto config=defaultMountConfig();config.max_files=3;config.disk_status_check_enable=true;
        CHECK(volume.mountSdspi("/sd",host,slot,config)==ESP_OK);
        CHECK(volume.backend()==Backend::Sdspi&&volume.card()&&volume.partitionLabel().empty());
        CHECK(sdk.lastHost==&host&&sdk.lastSlot==&slot&&sdk.lastConfig.max_files==3&&sdk.lastConfig.disk_status_check_enable);
        Volume same;auto before=sdk.calls.size();
        CHECK(same.mountSdspi("/other",host,slot)==ESP_ERR_INVALID_STATE&&sdk.calls.size()==before);
        sdspi_device_config_t otherSlot{2,13};CHECK(same.mountSdspi("/other",host,otherSlot)==ESP_OK);
        CHECK(volume.unmount()==ESP_OK);CHECK(sdk.count("unmountSd")==1);
    }
    sdk.clean();
    sdk.mountResult=ESP_ERR_TIMEOUT;
    { Volume volume;CHECK(volume.mountSdspi("/sd",host,slot)==ESP_ERR_TIMEOUT);unmounted(volume); }
    sdk.mountResult=ESP_OK;
#if SOC_SDMMC_HOST_SUPPORTED
    sdmmc_slot_config_t mmcSlot{4};
    {
        Volume volume;CHECK(volume.mountSdmmc("/mmc",host,mmcSlot)==ESP_OK);
        CHECK(volume.backend()==Backend::Sdmmc&&volume.card()&&sdk.lastHost==&host&&sdk.lastSlot==&mmcSlot);
        Volume same;const auto before=sdk.calls.size();
        CHECK(same.mountSdmmc("/duplicate",host,&mmcSlot)==ESP_ERR_INVALID_STATE&&sdk.calls.size()==before);
        sdmmc_host_t otherHost{3,0};CHECK(same.mountSdmmc("/other",otherHost,mmcSlot)==ESP_OK);
    }
    sdk.clean();
    { Volume volume;CHECK(volume.mountSdmmc("/mmc",host,nullptr)==ESP_ERR_INVALID_ARG);unmounted(volume); }
    sdk.mountResult=ESP_FAIL;
    { Volume volume;CHECK(volume.mountSdmmc("/mmc",host,mmcSlot)==ESP_FAIL);unmounted(volume); }
    sdk.mountResult=ESP_OK;
#else
    { Volume volume;const auto before=sdk.calls.size();
      CHECK(volume.mountSdmmc("/mmc",host,nullptr)==ESP_ERR_NOT_SUPPORTED&&sdk.calls.size()==before);unmounted(volume); }
#endif
    sdk.successWithoutHandle=true;
    { Volume volume;CHECK(volume.mountSdspi("/sd",host,slot)==ESP_ERR_INVALID_STATE);unmounted(volume); }
    sdk.successWithoutHandle=false;sdk.clean();
}
void teardownErrors() {
    sdk.reset();
    for(auto backend:std::array<Backend,3>{Backend::Flash,Backend::FlashReadOnly,Backend::Sdspi}) {
        const auto before=sdk.calls.size();
        {
            Volume volume;sdmmc_host_t host{2,0};sdspi_device_config_t slot{2,12};
            if(backend==Backend::Flash) CHECK(volume.mountFlash("/fat","storage")==ESP_OK);
            else if(backend==Backend::FlashReadOnly) CHECK(volume.mountFlashReadOnly("/fat","storage")==ESP_OK);
            else CHECK(volume.mountSdspi("/fat",host,slot)==ESP_OK);
            sdk.unmountResult=ESP_FAIL;CHECK(volume.unmount()==ESP_FAIL);unmounted(volume);
            const auto count=sdk.calls.size();CHECK(volume.unmount()==ESP_ERR_INVALID_STATE&&sdk.calls.size()==count);
        }
        CHECK(sdk.calls.size()==before+2);sdk.unmountResult=ESP_OK;
        { Volume retry;CHECK(retry.mountFlash("/fat","storage")==ESP_OK); }
        sdk.clean();
    }
}
void formatAndSpace() {
    sdk.reset();
    {
        Volume volume;CHECK(volume.mountFlash("/fat","storage")==ESP_OK);
        CHECK(volume.format()==ESP_OK&&volume.mounted());CHECK(sdk.count("formatFlash")==1&&sdk.count("space")==1);
        Usage output{1,2};sdk.infoResult=ESP_FAIL;
        CHECK(volume.space(output)==ESP_FAIL&&output.totalBytes==0&&output.freeBytes==0&&volume.mounted());
        sdk.infoResult=ESP_OK;
    }
    sdk.clean();
    for(auto backend:{Backend::Flash,Backend::Sdspi}) for(auto failure:std::array<int,4>{0,1,2,3}) {
        sdk.reset();
        {
            Volume volume;sdmmc_host_t host{2,0};sdspi_device_config_t slot{2,12};
            if(backend==Backend::Flash) CHECK(volume.mountFlash("/fat","storage")==ESP_OK);
            else CHECK(volume.mountSdspi("/fat",host,slot)==ESP_OK);
            // 0: error while still owning context. 1: error after recycling.
            // 2: apparent SDK success after failed remount/recycledcard.
            // 3: success with a failed post-format filesystem probe.
            sdk.formatResult=failure<2?ESP_ERR_NO_MEM:ESP_OK;
            sdk.formatRecycles=failure==1||failure==2;
            sdk.infoResult=failure==3?ESP_FAIL:ESP_OK;
            sdk.unmountResult=failure==3?ESP_ERR_TIMEOUT:ESP_OK;
            const auto expected=failure<2?ESP_ERR_NO_MEM:failure==2?ESP_ERR_INVALID_STATE:ESP_FAIL;
            CHECK(volume.format()==expected);unmounted(volume);
            CHECK(sdk.count(backend==Backend::Flash?"unmountFlash":"unmountSd")==1);
            const auto calls=sdk.calls.size();CHECK(volume.unmount()==ESP_ERR_INVALID_STATE&&sdk.calls.size()==calls);
        }
        sdk.clean();
    }
    sdk.reset();
    {
        Volume volume;sdmmc_host_t host{2,0};sdspi_device_config_t slot{2,12};
        CHECK(volume.mountSdspi("/sd",host,slot)==ESP_OK);CHECK(volume.format()==ESP_OK&&volume.mounted()&&volume.card());
        CHECK(sdk.count("formatSd")==1&&sdk.count("space")==1);
    }
    sdk.clean();
}
void lifetimeCycles() {
    sdk.reset();
    for(unsigned i=0;i<256;++i) {
        Volume volume;
        CHECK(volume.mountFlash(i%2?"/fat/a":"/fat/b","storage")==ESP_OK);
        if(i%3==0) CHECK(volume.unmount()==ESP_OK);
    }
    CHECK(sdk.count("mountFlash")==256&&sdk.count("unmountFlash")==256);sdk.clean();
}
}
int main() {
    defaultsAndFlash();inputs();mountFailureAndRetry();readOnly();registry();sdDispatchAndRegistry();
    teardownErrors();formatAndSpace();lifetimeCycles();
    std::printf("FAT_FILESYSTEM_SDK_CONTRACT_OK checks=%zu sdmmc_supported=%d lifetime_cycles=256\n",checks,SOC_SDMMC_HOST_SUPPORTED);
}

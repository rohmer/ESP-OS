#include "fat_filesystem/Volume.h"
#include "esp_partition.h"
#include <algorithm>
#include <cstring>

namespace espos::fat {
namespace {
static_assert(ESP_VFS_PATH_MAX>=3);
static_assert(FF_VOLUMES>0);
struct Reservation {
    Volume* owner{nullptr};
    Backend backend{Backend::None};
    int slot{0},chipSelect{0};
};
// Lifecycle calls across all Volume instances are externally serialized.
// SDK-owned allocations and disk registry retain their native contracts.
std::array<Reservation,FF_VOLUMES> reservations{};

bool flash(Backend backend) noexcept { return backend==Backend::Flash||backend==Backend::FlashReadOnly; }
bool reserved(const Volume* owner) noexcept {
    for(const auto& record:reservations) if(record.owner==owner) return true;
    return false;
}
esp_err_t reserve(Volume& owner,Backend backend,int slot=0,int chipSelect=0) noexcept {
    Reservation* unused=nullptr;
    for(auto& record:reservations) {
        if(!record.owner) { if(!unused) unused=&record; continue; }
        if(record.owner==&owner||record.owner->basePath()==owner.basePath()) return ESP_ERR_INVALID_STATE;
        if(flash(record.backend)&&flash(backend)&&record.owner->partitionLabel()==owner.partitionLabel())
            return ESP_ERR_INVALID_STATE;
        if(record.backend==backend&&(backend==Backend::Sdmmc||backend==Backend::Sdspi)&&record.slot==slot&&
           (backend==Backend::Sdmmc||record.chipSelect==chipSelect)) return ESP_ERR_INVALID_STATE;
    }
    if(!unused) return ESP_ERR_NO_MEM;
    *unused={&owner,backend,slot,chipSelect};
    return ESP_OK;
}
void release(Volume* owner) noexcept {
    for(auto& record:reservations) if(record.owner==owner) record={};
}
bool pathValid(std::string_view path) noexcept {
    if(path.size()<2||path.size()>MaximumBasePathBytes||path.front()!='/'||path.back()=='/') return false;
    for(unsigned char c:path) if(c<32||c==127||c=='\\') return false;
    std::size_t pos=1;
    while(pos<path.size()) {
        const auto end=path.find('/',pos);
        const auto segment=path.substr(pos,end==std::string_view::npos?end:end-pos);
        if(segment.empty()||segment=="."||segment=="..") return false;
        if(end==std::string_view::npos) break;
        pos=end+1;
    }
    return true;
}
bool labelValid(std::string_view label) noexcept {
    if(label.empty()||label.size()>MaximumPartitionLabelBytes) return false;
    for(unsigned char c:label) if(c<32||c==127) return false;
    return true;
}
bool configValid(const esp_vfs_fat_mount_config_t& config) noexcept {
    // The native VFS cannot expose more simultaneous descriptors, and bounding
    // this native int also avoids overflowing the SDK's FIL allocation size.
    return config.max_files>=1&&config.max_files<=MAX_FDS;
}
template<std::size_t N> void copy(std::array<char,N>& destination,std::string_view value) noexcept {
    destination.fill('\0');
    if(!value.empty()) std::memcpy(destination.data(),value.data(),value.size());
}
}

Volume::~Volume() noexcept {
    if(mounted()) (void)unmount();
    else clear();
}
void Volume::clear() noexcept {
    release(this);
    path_.fill('\0');label_.fill('\0');backend_=Backend::None;
    wlHandle_=WL_INVALID_HANDLE;card_=nullptr;
}
esp_err_t Volume::mountFlash(std::string_view basePath,std::string_view partitionLabel,
                            const esp_vfs_fat_mount_config_t& config) noexcept {
    if(mounted()||reserved(this)) return ESP_ERR_INVALID_STATE;
    if(!pathValid(basePath)||!labelValid(partitionLabel)||!configValid(config)) return ESP_ERR_INVALID_ARG;
    copy(path_,basePath);copy(label_,partitionLabel);
    const auto registration=reserve(*this,Backend::Flash);
    if(registration!=ESP_OK) { clear();return registration; }
    // With an explicit label the native writable helper selects SUBTYPE_ANY.
    // A FAT-volume owner deliberately narrows that to a dedicated data,FAT
    // entry before wl_mount can initialize metadata on an unintended partition.
    if(!esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_FAT,label_.data())) {
        clear();return ESP_ERR_NOT_FOUND;
    }
    wl_handle_t handle=WL_INVALID_HANDLE;
    const auto result=esp_vfs_fat_spiflash_mount_rw_wl(path_.data(),label_.data(),&config,&handle);
    if(result!=ESP_OK) {
        // SDK 6.1's helper can leave the successful wear-levelling allocation
        // alive when the later FAT/VFS stage fails (including no free drive).
        if(handle!=WL_INVALID_HANDLE) (void)wl_unmount(handle);
        clear();return result;
    }
    if(handle==WL_INVALID_HANDLE) { clear();return ESP_ERR_INVALID_STATE; }
    wlHandle_=handle;backend_=Backend::Flash;
    return ESP_OK;
}
esp_err_t Volume::mountFlashReadOnly(std::string_view basePath,std::string_view partitionLabel,int maxFiles) noexcept {
    if(mounted()||reserved(this)) return ESP_ERR_INVALID_STATE;
    auto config=defaultMountConfig();config.max_files=maxFiles;
    if(!pathValid(basePath)||!labelValid(partitionLabel)||!configValid(config)) return ESP_ERR_INVALID_ARG;
    copy(path_,basePath);copy(label_,partitionLabel);
    const auto registration=reserve(*this,Backend::FlashReadOnly);
    if(registration!=ESP_OK) { clear();return registration; }
    const auto result=esp_vfs_fat_spiflash_mount_ro(path_.data(),label_.data(),&config);
    if(result!=ESP_OK) { clear();return result; }
    backend_=Backend::FlashReadOnly;return ESP_OK;
}
esp_err_t Volume::mountSdmmc(std::string_view basePath,const sdmmc_host_t& host,const void* slotConfig,
                            const esp_vfs_fat_mount_config_t& config) noexcept {
    if(mounted()||reserved(this)) return ESP_ERR_INVALID_STATE;
#if !SOC_SDMMC_HOST_SUPPORTED
    (void)basePath;(void)host;(void)slotConfig;(void)config;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if(!pathValid(basePath)||!slotConfig||!configValid(config)) return ESP_ERR_INVALID_ARG;
    copy(path_,basePath);
    const auto registration=reserve(*this,Backend::Sdmmc,host.slot);
    if(registration!=ESP_OK) { clear();return registration; }
    sdmmc_card_t* card=nullptr;
    const auto result=esp_vfs_fat_sdmmc_mount(path_.data(),&host,slotConfig,&config,&card);
    if(result!=ESP_OK) { clear();return result; }
    if(!card) { clear();return ESP_ERR_INVALID_STATE; }
    card_=card;backend_=Backend::Sdmmc;
    return ESP_OK;
#endif
}
esp_err_t Volume::mountSdspi(std::string_view basePath,const sdmmc_host_t& host,const sdspi_device_config_t& slot,
                            const esp_vfs_fat_mount_config_t& config) noexcept {
    if(mounted()||reserved(this)) return ESP_ERR_INVALID_STATE;
    if(!pathValid(basePath)||!configValid(config)) return ESP_ERR_INVALID_ARG;
    copy(path_,basePath);
    const auto registration=reserve(*this,Backend::Sdspi,static_cast<int>(slot.host_id),static_cast<int>(slot.gpio_cs));
    if(registration!=ESP_OK) { clear();return registration; }
    sdmmc_card_t* card=nullptr;
    const auto result=esp_vfs_fat_sdspi_mount(path_.data(),&host,&slot,&config,&card);
    if(result!=ESP_OK) { clear();return result; }
    if(!card) { clear();return ESP_ERR_INVALID_STATE; }
    card_=card;backend_=Backend::Sdspi;
    return ESP_OK;
}
esp_err_t Volume::unmount() noexcept {
    if(!mounted()) return ESP_ERR_INVALID_STATE;
    esp_err_t result=ESP_ERR_INVALID_STATE;
    switch(backend_) {
    case Backend::Flash:
        result=esp_vfs_fat_spiflash_unmount_rw_wl(path_.data(),wlHandle_);break;
    case Backend::FlashReadOnly:
        result=esp_vfs_fat_spiflash_unmount_ro(path_.data(),label_.data());break;
    case Backend::Sdmmc:
    case Backend::Sdspi:
        result=esp_vfs_fat_sdcard_unmount(path_.data(),card_);break;
    case Backend::None: break;
    }
    // SDK teardown may already have freed handles/context before reporting an
    // error. Forget ownership on every attempt, never issue a destructor retry.
    clear();return result;
}
esp_err_t Volume::format() noexcept {
    if(!mounted()) return ESP_ERR_INVALID_STATE;
    if(backend_==Backend::FlashReadOnly) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t result=ESP_ERR_INVALID_STATE;
    if(backend_==Backend::Flash) result=esp_vfs_fat_spiflash_format_rw_wl(path_.data(),label_.data());
    else result=esp_vfs_fat_sdcard_format(path_.data(),card_);
    if(result==ESP_OK) {
        // Native format helpers can recycle a failed remount. In SDK 6.1 the
        // SD helper may even return the earlier successful format result.
        Usage ignored;
        result=space(ignored);
    }
    if(result!=ESP_OK) (void)unmount();
    return result;
}
esp_err_t Volume::space(Usage& output) const noexcept {
    output={};
    if(!mounted()) return ESP_ERR_INVALID_STATE;
    std::uint64_t total=0,free=0;
    const auto result=esp_vfs_fat_info(path_.data(),&total,&free);
    if(result==ESP_OK) output={total,free};
    return result;
}
} // namespace espos::fat

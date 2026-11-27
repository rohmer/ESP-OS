#include <FatFilesystem.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
unsigned checks=0;
#define CHECK(value) do {++checks;if(!(value)){std::printf("FAT_FILESYSTEM_FIRMWARE_FAILED line=%d check=%u errno=%d: %s\n",__LINE__,checks,errno,#value);std::fflush(stdout);std::abort();}}while(false)
esp_vfs_fat_mount_config_t options(bool initialize=false) {
    esp_vfs_fat_mount_config_t config{};config.max_files=5;config.allocation_unit_size=4096;
    config.format_if_mount_failed=initialize;return config;
}
void readonlyImage() {
    espos::fat::Volume ro;
    CHECK(ro.mountFlashReadOnly("/ro","fat_ro",3)==ESP_OK);
    CHECK(ro.mounted());CHECK(ro.format()!=ESP_OK);
    auto* input=std::fopen("/ro/SEED.TXT","rb");CHECK(input!=nullptr);
    std::array<char,64> text{};CHECK(std::fgets(text.data(),text.size(),input)!=nullptr);
    CHECK(std::strcmp(text.data(),"ESP-OS raw FAT fixture.\n")==0);CHECK(std::fclose(input)==0);
    errno=0;auto* output=std::fopen("/ro/NEW.TXT","wb");
    if(output) {
        const auto written=std::fwrite("forbidden",1,9,output);
        const auto flushed=std::fflush(output);const auto closed=std::fclose(output);
        CHECK(written!=9||flushed!=0||closed!=0);
    }
    else CHECK(errno!=0);
    CHECK(ro.unmount()==ESP_OK);CHECK(!ro.mounted());
    std::puts("FAT_FILESYSTEM_RAW_RO_OK");
}
void fileOperations(espos::fat::Volume& volume) {
    espos::fat::Usage initial{};CHECK(volume.space(initial)==ESP_OK);
    CHECK(initial.totalBytes>0&&initial.freeBytes<=initial.totalBytes);
    CHECK(::mkdir("/rw/dir",0770)==0);
    auto* file=std::fopen("/rw/dir/data.bin","w+b");CHECK(file!=nullptr);
    std::array<unsigned char,257> block{};
    for(unsigned chunk=0;chunk<32;++chunk) {
        for(std::size_t i=0;i<block.size();++i)block[i]=static_cast<unsigned char>((chunk*257+i)%251);
        CHECK(std::fwrite(block.data(),1,block.size(),file)==block.size());
    }
    CHECK(std::fflush(file)==0);CHECK(::fsync(::fileno(file))==0);
    CHECK(std::fseek(file,100,SEEK_SET)==0);CHECK(std::ftell(file)==100);
    CHECK(std::fread(block.data(),1,16,file)==16);
    for(unsigned i=0;i<16;++i)CHECK(block[i]==static_cast<unsigned char>((100+i)%251));
    CHECK(std::fclose(file)==0);
    file=std::fopen("/rw/dir/data.bin","ab");CHECK(file!=nullptr);
    CHECK(std::fwrite("append",1,6,file)==6);CHECK(std::fclose(file)==0);
    struct stat status{};CHECK(::stat("/rw/dir/data.bin",&status)==0);CHECK(status.st_size==32*257+6);
    CHECK(::rename("/rw/dir/data.bin","/rw/dir/moved.bin")==0);
    CHECK(::access("/rw/dir/data.bin",F_OK)!=0);CHECK(::access("/rw/dir/moved.bin",F_OK)==0);
    const int descriptor=::open("/rw/dir/posix.bin",O_CREAT|O_EXCL|O_RDWR,0600);CHECK(descriptor>=0);
    CHECK(::write(descriptor,"abc",3)==3);CHECK(::lseek(descriptor,1,SEEK_SET)==1);
    char byte=0;CHECK(::read(descriptor,&byte,1)==1&&byte=='b');CHECK(::fsync(descriptor)==0);
    CHECK(::fstat(descriptor,&status)==0&&status.st_size==3);CHECK(::close(descriptor)==0);
    auto* directory=::opendir("/rw/dir");CHECK(directory!=nullptr);unsigned entries=0;
    while(auto* item=::readdir(directory))if(std::strcmp(item->d_name,".")&&std::strcmp(item->d_name,".."))++entries;
    CHECK(entries==2);CHECK(::closedir(directory)==0);
    espos::fat::Usage occupied{};CHECK(volume.space(occupied)==ESP_OK);CHECK(occupied.freeBytes<initial.freeBytes);
    CHECK(::unlink("/rw/dir/moved.bin")==0);CHECK(::unlink("/rw/dir/posix.bin")==0);CHECK(::rmdir("/rw/dir")==0);
    std::puts("FAT_FILESYSTEM_FILE_OPERATIONS_OK");
}
void persistentState(unsigned value) {
    auto* file=std::fopen("/rw/state.bin","wb");CHECK(file!=nullptr);
    CHECK(std::fwrite(&value,sizeof(value),1,file)==1);CHECK(std::fflush(file)==0);
    CHECK(::fsync(::fileno(file))==0);CHECK(std::fclose(file)==0);
}
void readState(unsigned expected) {
    auto* file=std::fopen("/rw/state.bin","rb");CHECK(file!=nullptr);unsigned value=0;
    CHECK(std::fread(&value,sizeof(value),1,file)==1&&value==expected);CHECK(std::fclose(file)==0);
}
void run() {
    // An explicit label is not permission to reinterpret NVS as a FAT/WL
    // partition, even if an application requested initialization on failure.
    {espos::fat::Volume wrongType;CHECK(wrongType.mountFlash("/nvsfat","nvs",options(true))==ESP_ERR_NOT_FOUND);CHECK(!wrongType.mounted());}
    readonlyImage();
    espos::fat::Volume volume;
    CHECK(!volume.mounted());
    const auto normal=options();CHECK(!normal.format_if_mount_failed);
    const auto initialMount=volume.mountFlash("/rw","fat_rw",normal);
    if(initialMount==ESP_OK) {
        readState(99);CHECK(volume.unmount()==ESP_OK);
        std::puts("FAT_FILESYSTEM_REBOOT_RESTORE_OK state=99");
        std::puts("FAT_FILESYSTEM_FIRMWARE_DONE");std::fflush(stdout);return;
    }
    CHECK(initialMount!=ESP_OK);CHECK(!volume.mounted());
    // Only this fixture's freshly merged, disposable emulator partition may be
    // initialized. Real application examples keep this option false.
    std::puts("FAT_FILESYSTEM_NO_FORMAT_FALLBACK_OK");
    CHECK(volume.mountFlash("/rw","fat_rw",options(true))==ESP_OK);CHECK(volume.mounted());
    fileOperations(volume);persistentState(0);CHECK(volume.unmount()==ESP_OK);
    const auto heapBefore=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for(unsigned cycle=0;cycle<16;++cycle) {
        CHECK(volume.mountFlash("/rw","fat_rw",normal)==ESP_OK);readState(cycle);persistentState(cycle+1);
        CHECK(volume.unmount()==ESP_OK);CHECK(!volume.mounted());
    }
    const auto heapAfter=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    CHECK(heapAfter==heapBefore);
    CHECK(volume.mountFlash("/rw","fat_rw",normal)==ESP_OK);readState(16);
    CHECK(volume.format()==ESP_OK);CHECK(volume.mounted());CHECK(::access("/rw/state.bin",F_OK)!=0);
    CHECK(volume.unmount()==ESP_OK);
    {espos::fat::Volume temporary;CHECK(temporary.mountFlash("/rw","fat_rw",normal)==ESP_OK);persistentState(99);}
    CHECK(volume.mountFlash("/rw","fat_rw",normal)==ESP_OK);readState(99);CHECK(volume.unmount()==ESP_OK);
    std::printf("FAT_FILESYSTEM_SDK_OK checks=%u remount_cycles=16 heap_before=%u heap_after=%u\n",checks,static_cast<unsigned>(heapBefore),static_cast<unsigned>(heapAfter));
    std::puts("FAT_FILESYSTEM_FIRMWARE_DONE");std::fflush(stdout);
}
}
extern "C" void app_main() {run();}

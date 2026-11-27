#include <FatFilesystem.h>
#include <array>
#include <cstdio>
#include <esp_log.h>
extern "C" void app_main() {
    constexpr const char* tag="fat_flash_example";
    espos::fat::Volume writable,assets;
    auto result=writable.mountFlash("/fat","storage");
    if(result!=ESP_OK){ESP_LOGE(tag,"Writable FAT mount failed: %s; no format fallback",esp_err_to_name(result));return;}
    result=assets.mountFlashReadOnly("/assets","assets",3);
    if(result!=ESP_OK){ESP_LOGE(tag,"Raw read-only FAT mount failed: %s",esp_err_to_name(result));return;}
    auto* input=std::fopen("/assets/SEED.TXT","rb");
    if(!input){ESP_LOGE(tag,"Cannot open read-only seed file");return;}
    std::array<char,80> line{};const bool read=std::fgets(line.data(),line.size(),input)!=nullptr;
    const bool closed=std::fclose(input)==0;
    if(!read||!closed){ESP_LOGE(tag,"Seed read failed");return;}
    ESP_LOGI(tag,"Asset: %s",line.data());
    auto* log=std::fopen("/fat/log.txt","ab");
    if(!log){ESP_LOGE(tag,"Cannot open writable log file");return;}
    constexpr char message[]="ESP-OS FAT example ran.\n";
    const bool written=std::fwrite(message,1,sizeof(message)-1,log)==sizeof(message)-1;
    const bool flushed=std::fflush(log)==0;const bool logClosed=std::fclose(log)==0;
    if(!written||!flushed||!logClosed){ESP_LOGE(tag,"Log append failed");return;}
    espos::fat::Usage usage{};
    if(writable.space(usage)==ESP_OK)ESP_LOGI(tag,"Free %llu of %llu bytes",static_cast<unsigned long long>(usage.freeBytes),static_cast<unsigned long long>(usage.totalBytes));
    // All FILE/DIR/fd/FatFs handles are closed before these lifecycle calls.
    result=assets.unmount();if(result!=ESP_OK){ESP_LOGE(tag,"Asset unmount: %s",esp_err_to_name(result));return;}
    result=writable.unmount();if(result!=ESP_OK){ESP_LOGE(tag,"Writable unmount: %s",esp_err_to_name(result));return;}
    ESP_LOGI(tag,"FAT_FLASH_EXAMPLE_OK");
}

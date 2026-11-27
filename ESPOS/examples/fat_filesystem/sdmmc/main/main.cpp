#include <FatFilesystem.h>
#include <array>
#include <cstdio>
#include <esp_log.h>
#include <sdkconfig.h>
extern "C" void app_main() {
    constexpr const char* tag="fat_sdmmc_example";
#if !SOC_SDMMC_HOST_SUPPORTED
    ESP_LOGE(tag,"This target has no native SDMMC host; use the SDSPI example");
#else
#if CONFIG_FAT_SDMMC_ENABLED
    constexpr bool enabled=true;
#else
    constexpr bool enabled=false;
#endif
    if(!enabled||CONFIG_FAT_SDMMC_CLK<0||CONFIG_FAT_SDMMC_CMD<0||CONFIG_FAT_SDMMC_D0<0) {
        ESP_LOGE(tag,"Enable the example and configure CLK/CMD/DAT0 from the board schematic");return;
    }
    if(CONFIG_FAT_SDMMC_CLK==CONFIG_FAT_SDMMC_CMD||CONFIG_FAT_SDMMC_CLK==CONFIG_FAT_SDMMC_D0||CONFIG_FAT_SDMMC_CMD==CONFIG_FAT_SDMMC_D0) {
        ESP_LOGE(tag,"SD signals need distinct GPIOs");return;
    }
    sdmmc_host_t host=SDMMC_HOST_DEFAULT();host.flags=SDMMC_HOST_FLAG_1BIT;
    sdmmc_slot_config_t slot=SDMMC_SLOT_CONFIG_DEFAULT();slot.width=1;
#if SOC_SDMMC_USE_GPIO_MATRIX
    slot.clk=static_cast<gpio_num_t>(CONFIG_FAT_SDMMC_CLK);
    slot.cmd=static_cast<gpio_num_t>(CONFIG_FAT_SDMMC_CMD);
    slot.d0=static_cast<gpio_num_t>(CONFIG_FAT_SDMMC_D0);
#else
    // Fixed-IOMUX targets cannot route arbitrary configured GPIOs.
    if(slot.clk!=CONFIG_FAT_SDMMC_CLK||slot.cmd!=CONFIG_FAT_SDMMC_CMD||slot.d0!=CONFIG_FAT_SDMMC_D0) {
        ESP_LOGE(tag,"Configured pins must match this target's fixed default SDMMC route");return;
    }
#endif
    espos::fat::Volume card;
    auto result=card.mountSdmmc("/sdcard",host,slot);
    if(result!=ESP_OK){ESP_LOGE(tag,"SDMMC mount failed: %s; card was not auto-formatted",esp_err_to_name(result));return;}
    auto* file=std::fopen("/sdcard/README.TXT","rb");
    if(file) {
        std::array<char,128> text{};const auto count=std::fread(text.data(),1,text.size()-1,file);
        const bool closed=std::fclose(file)==0;
        if(closed)ESP_LOGI(tag,"Read %u bytes from README.TXT",static_cast<unsigned>(count));
    } else ESP_LOGI(tag,"README.TXT is optional; no file was created");
    espos::fat::Usage usage{};
    if(card.space(usage)==ESP_OK)ESP_LOGI(tag,"Free %llu of %llu bytes",static_cast<unsigned long long>(usage.freeBytes),static_cast<unsigned long long>(usage.totalBytes));
    result=card.unmount();
    if(result!=ESP_OK){ESP_LOGE(tag,"SDMMC unmount: %s",esp_err_to_name(result));return;}
    ESP_LOGI(tag,"FAT_SDMMC_EXAMPLE_OK");
#endif
}

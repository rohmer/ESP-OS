#include <FatFilesystem.h>
#include <array>
#include <cstdio>
#include <driver/spi_master.h>
#include <esp_log.h>
#include <sdkconfig.h>
extern "C" void app_main() {
    constexpr const char* tag="fat_sdspi_example";
#if CONFIG_FAT_SDSPI_ENABLED
    constexpr bool enabled=true;
#else
    constexpr bool enabled=false;
#endif
    if(!enabled||CONFIG_FAT_SDSPI_MOSI<0||CONFIG_FAT_SDSPI_MISO<0||CONFIG_FAT_SDSPI_CLK<0||CONFIG_FAT_SDSPI_CS<0) {
        ESP_LOGE(tag,"Enable the example and configure MOSI/MISO/SCLK/CS from the board schematic");return;
    }
    const std::array<int,4> pins{CONFIG_FAT_SDSPI_MOSI,CONFIG_FAT_SDSPI_MISO,CONFIG_FAT_SDSPI_CLK,CONFIG_FAT_SDSPI_CS};
    for(std::size_t i=0;i<pins.size();++i)for(std::size_t j=0;j<i;++j)if(pins[i]==pins[j]) {ESP_LOGE(tag,"SPI signals need distinct GPIOs");return;}
    sdmmc_host_t host=SDSPI_HOST_DEFAULT();
    spi_bus_config_t bus{};bus.mosi_io_num=CONFIG_FAT_SDSPI_MOSI;bus.miso_io_num=CONFIG_FAT_SDSPI_MISO;bus.sclk_io_num=CONFIG_FAT_SDSPI_CLK;
    bus.quadwp_io_num=-1;bus.quadhd_io_num=-1;bus.max_transfer_sz=4096;
    const auto busId=static_cast<spi_host_device_t>(host.slot);
    auto result=spi_bus_initialize(busId,&bus,SPI_DMA_CH_AUTO);
    if(result!=ESP_OK){ESP_LOGE(tag,"SPI bus initialization: %s",esp_err_to_name(result));return;}
    {
        // This volume/device must be released before freeing its borrowed bus.
        espos::fat::Volume card;sdspi_device_config_t device=SDSPI_DEVICE_CONFIG_DEFAULT();
        device.host_id=busId;device.gpio_cs=static_cast<gpio_num_t>(CONFIG_FAT_SDSPI_CS);
        result=card.mountSdspi("/sdcard",host,device);
        if(result==ESP_OK) {
            auto* file=std::fopen("/sdcard/README.TXT","rb");
            if(file){std::array<char,128> text{};const auto count=std::fread(text.data(),1,text.size()-1,file);const bool closed=std::fclose(file)==0;if(closed)ESP_LOGI(tag,"Read %u bytes",static_cast<unsigned>(count));}
            else ESP_LOGI(tag,"README.TXT is optional; no file was created");
            result=card.unmount();if(result!=ESP_OK)ESP_LOGE(tag,"SDSPI unmount: %s",esp_err_to_name(result));
        } else ESP_LOGE(tag,"SDSPI mount: %s; no format fallback",esp_err_to_name(result));
    }
    const auto release=spi_bus_free(busId);
    if(release!=ESP_OK)ESP_LOGE(tag,"SPI bus release: %s",esp_err_to_name(release));
    if(result==ESP_OK&&release==ESP_OK)ESP_LOGI(tag,"FAT_SDSPI_EXAMPLE_OK");
}

#include "Fake.h"
namespace fake{
unsigned bus_calls=0,device_calls=0,remove_calls=0,live_sensors=0;
bool fail_bus=false,fail_device=false,fail_remove=false,hold_begin=false,entered_begin=false,release_begin=false;
int fail_sensor=-1;std::vector<int>begins;std::mutex gate;std::condition_variable changed;
i2c_master_bus_config_t last_bus{};i2c_device_config_t last_device{};
esp_err_t begin(int id){begins.push_back(id);if(hold_begin&&id==0){std::unique_lock lock(gate);entered_begin=true;changed.notify_all();changed.wait(lock,[]{return release_begin;});}return id==fail_sensor?ESP_ERR_TIMEOUT:ESP_OK;}
int bus;int devices[12];
}
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t*c,i2c_master_bus_handle_t*out){++fake::bus_calls;fake::last_bus=*c;if(fake::fail_bus)return ESP_FAIL;*out=&fake::bus;return ESP_OK;}
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,const i2c_device_config_t*c,i2c_master_dev_handle_t*out){if(bus!=&fake::bus)std::abort();++fake::device_calls;fake::last_device=*c;if(fake::fail_device)return ESP_ERR_NOT_FOUND;if(fake::device_calls>=12)std::abort();*out=&fake::devices[fake::device_calls];return ESP_OK;}
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device){if(!device)std::abort();++fake::remove_calls;return fake::fail_remove?ESP_FAIL:ESP_OK;}
const char* esp_err_to_name(esp_err_t){return "fake";}

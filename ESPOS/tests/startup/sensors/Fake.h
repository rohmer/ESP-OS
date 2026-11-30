#pragma once
#include "driver/i2c_master.h"
#include "Driver.h"
#include <cassert>
#include <condition_variable>
#include <mutex>
#include <vector>
namespace fake{
extern int bus;
extern unsigned bus_calls,device_calls,remove_calls,live_sensors;
extern bool fail_bus,fail_device,fail_remove,hold_begin,entered_begin,release_begin;
extern int fail_sensor;
extern std::vector<int> begins;
extern std::mutex gate;
extern std::condition_variable changed;
extern i2c_master_bus_config_t last_bus;
extern i2c_device_config_t last_device;
esp_err_t begin(int);
template<int Id>class Sensor:public Driver{
public:
 Sensor(Uuid uuid,i2c_master_dev_handle_t device):Driver("fake",uuid){if(!device)std::abort();++live_sensors;}
 ~Sensor()override{--live_sensors;}
 esp_err_t begin(){return fake::begin(Id);}
};
}

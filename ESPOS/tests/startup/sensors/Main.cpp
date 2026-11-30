#include "ConfigurationRuntime.h"
#include "Fake.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"Sensor startup check failed line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
using namespace espos;
void initial(){CHECK(configured_drivers_status()==ESP_ERR_NOT_FINISHED);CHECK(!configured_drivers_ready());}
#ifndef EMPTY_CONFIG
void ready(){initial();CHECK(initialize_configured_drivers_checked()==ESP_OK);CHECK(configured_drivers_ready()&&configured_drivers_status()==ESP_OK);CHECK(fake::bus_calls==1&&fake::device_calls==2);CHECK(fake::begins==std::vector<int>({0,1}));CHECK(fake::last_bus.sda_io_num==8&&fake::last_bus.scl_io_num==9&&fake::last_bus.flags.enable_internal_pullup);CHECK(fake::last_device.scl_speed_hz==100000);CHECK(driver_by_id("first")&&driver_by_id("second"));CHECK(driver_manager().list_drivers().size()==2);initialize_configured_drivers();CHECK(initialize_configured_drivers_checked()==ESP_OK&&fake::bus_calls==1&&fake::device_calls==2);}
void error_case(const char*mode){initial();esp_err_t expected=ESP_ERR_TIMEOUT;if(!std::strcmp(mode,"bus_failure")){fake::fail_bus=true;expected=ESP_FAIL;}else if(!std::strcmp(mode,"device_failure")){fake::fail_device=true;expected=ESP_ERR_NOT_FOUND;}else {fake::fail_sensor=!std::strcmp(mode,"second_sensor_failure")?1:0;fake::fail_remove=true;}
 CHECK(initialize_configured_drivers_checked()==expected);CHECK(configured_drivers_status()==expected&&!configured_drivers_ready());const auto bus_calls=fake::bus_calls,device_calls=fake::device_calls;CHECK(initialize_configured_drivers_checked()==expected);initialize_configured_drivers();CHECK(fake::bus_calls==bus_calls&&fake::device_calls==device_calls);if(fake::fail_bus)CHECK(fake::device_calls==0&&fake::begins.empty());else if(fake::fail_device)CHECK(fake::begins.empty());else {CHECK(fake::remove_calls==1);CHECK(fake::begins.size()==static_cast<std::size_t>(fake::fail_sensor+1));CHECK(driver_manager().list_drivers().size()==static_cast<std::size_t>(fake::fail_sensor));}}
void registration_failure(){ready();const auto first=driver_by_id("first");CHECK(first);const auto removed=fake::remove_calls;const auto alive=fake::live_sensors;detail::I2cBus bus{&fake::bus,100000};Driver::Uuid uuid{};uuid[0]=13;CHECK(detail::add_i2c_driver<fake::Sensor<2>>("first",uuid,bus,0x48)==ESP_ERR_INVALID_STATE);CHECK(fake::remove_calls==removed+1&&fake::live_sensors==alive);CHECK(driver_by_id("first")==first&&driver_manager().list_drivers().size()==2);CHECK(!detail::register_driver("null",{}));const auto count=fake::device_calls;CHECK(detail::add_i2c_driver<fake::Sensor<3>>("bad",uuid,{nullptr,100000,ESP_ERR_NOT_FOUND},0x48)==ESP_ERR_NOT_FOUND);CHECK(detail::add_i2c_driver<fake::Sensor<3>>("bad",uuid,{nullptr,100000},0x48)==ESP_ERR_INVALID_STATE);CHECK(fake::device_calls==count);}
void concurrent(){initial();fake::hold_begin=true;esp_err_t result=ESP_FAIL;std::thread worker([&]{result=initialize_configured_drivers_checked();});{std::unique_lock lock(fake::gate);CHECK(fake::changed.wait_for(lock,std::chrono::seconds(3),[]{return fake::entered_begin;}));CHECK(configured_drivers_status()==ESP_ERR_NOT_FINISHED&&!configured_drivers_ready());fake::release_begin=true;fake::changed.notify_all();}worker.join();CHECK(result==ESP_OK&&configured_drivers_ready());CHECK(initialize_configured_drivers_checked()==ESP_OK&&fake::bus_calls==1);}
#endif
int main(int argc,char**argv){CHECK(argc==2);
#ifdef EMPTY_CONFIG
 (void)argv;initial();CHECK(initialize_configured_drivers_checked()==ESP_OK&&configured_drivers_ready());CHECK(fake::bus_calls==0&&fake::device_calls==0);initialize_configured_drivers();CHECK(configured_drivers_ready());
#else
 if(!std::strcmp(argv[1],"ready"))ready();else if(!std::strcmp(argv[1],"registration_failure"))registration_failure();else if(!std::strcmp(argv[1],"concurrent"))concurrent();else error_case(argv[1]);
#endif
 std::printf("Configured sensor startup: %u checks passed\n",checks);}

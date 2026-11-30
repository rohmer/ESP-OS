#pragma once
#include <cstdint>
#include "esp_err.h"
using gpio_num_t=int;using i2c_master_bus_handle_t=void*;using i2c_master_dev_handle_t=void*;
constexpr int I2C_CLK_SRC_DEFAULT=0,I2C_ADDR_BIT_LEN_7=0;
struct i2c_master_bus_config_t{int i2c_port;gpio_num_t sda_io_num,scl_io_num;int clk_source;std::uint8_t glitch_ignore_cnt;struct{bool enable_internal_pullup;}flags;};
struct i2c_device_config_t{int dev_addr_length;std::uint16_t device_address;std::uint32_t scl_speed_hz;};
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t*,i2c_master_bus_handle_t*);
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t,const i2c_device_config_t*,i2c_master_dev_handle_t*);
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t);

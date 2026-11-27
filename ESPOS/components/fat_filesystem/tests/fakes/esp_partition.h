#pragma once
#include <cstdint>
using esp_partition_type_t=std::uint8_t;
using esp_partition_subtype_t=std::uint8_t;
inline constexpr esp_partition_type_t ESP_PARTITION_TYPE_DATA=1;
inline constexpr esp_partition_subtype_t ESP_PARTITION_SUBTYPE_DATA_FAT=0x81;
struct esp_partition_t { char label[17]; };
extern "C" const esp_partition_t* esp_partition_find_first(esp_partition_type_t type,esp_partition_subtype_t subtype,const char* label);

#pragma once
#include "soc/soc_caps.h"
#if SOC_SDMMC_HOST_SUPPORTED
#include "sd_protocol_types.h"
struct sdmmc_slot_config_t { int width; };
#endif

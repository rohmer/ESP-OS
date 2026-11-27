#pragma once
#define SOC_ADC_PERIPH_NUM 2
#define SOC_ADC_MAX_CHANNEL_NUM 10
#define SOC_ADC_CHANNEL_NUM(unit) ((unit) == 0 ? 8 : 10)
#if SOC_DAC_SUPPORTED
#define SOC_DAC_CHAN_NUM 2
#endif

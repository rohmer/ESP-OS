#pragma once

// Application-owned peripheral controllers. Construct in stable storage and
// explicitly open/configure them after ESP-IDF startup.
#include "ADC/AdcDriver/AdcDriver.h"
#include "DAC/DacDriver/DacDriver.h"
#include "GPTimer/GpTimerDriver/GpTimerDriver.h"
#include "TWAI/TwaiController/TwaiController.h"
#include "GPIO/GpioDriver/GpioDriver.h"
#include "LEDC/LedcDriver/LedcDriver.h"
#include "RMT/RmtDriver/RmtDriver.h"
#include "PCNT/PcntDriver/PcntDriver.h"

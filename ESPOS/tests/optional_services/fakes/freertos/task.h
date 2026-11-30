#pragma once
#include "FreeRTOS.h"
#include "FakeSdk.h"
inline TaskHandle_t xTaskCreateStaticPinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned,StackType_t*,StaticTask_t*,int){return reinterpret_cast<void*>(1);}
inline void xTaskNotifyGive(TaskHandle_t){fixture::notifications++;}
inline std::uint32_t ulTaskNotifyTake(unsigned,TickType_t){return 0;}
inline void vTaskDelay(TickType_t ticks){fixture::clockUs+=static_cast<std::int64_t>(ticks)*1000;}

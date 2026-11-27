#pragma once
#include "FreeRTOS.h"
struct StaticQueue_t {
    std::uint8_t* bytes;
    std::size_t item_size, capacity, begin, count;
};
using QueueHandle_t = StaticQueue_t*;
QueueHandle_t xQueueCreateStatic(UBaseType_t, UBaseType_t, std::uint8_t*, StaticQueue_t*);
void vQueueDelete(QueueHandle_t);
BaseType_t xQueueSendFromISR(QueueHandle_t, const void*, BaseType_t*);
BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t);

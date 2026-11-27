#pragma once
#include "FreeRTOS.h"
#ifdef __cplusplus
extern "C" {
#endif
struct FakeTask;
typedef struct FakeTask* TaskHandle_t;
typedef void (*TaskFunction_t)(void*);
TaskHandle_t xTaskCreateStatic(TaskFunction_t,const char*,configSTACK_DEPTH_TYPE,void*,UBaseType_t,StackType_t*,StaticTask_t*);
TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t,const char*,configSTACK_DEPTH_TYPE,void*,UBaseType_t,StackType_t*,StaticTask_t*,BaseType_t);
void xTaskNotifyGive(TaskHandle_t);
uint32_t ulTaskNotifyTake(BaseType_t,TickType_t);
void vTaskDelay(TickType_t);
void vTaskSuspend(TaskHandle_t);
void vTaskDelete(TaskHandle_t);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TaskHandle_t xTaskGetCurrentTaskHandleForCore(BaseType_t);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t);
#ifdef __cplusplus
}
#endif

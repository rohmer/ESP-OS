#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
typedef uint32_t StackType_t;
typedef uint32_t configSTACK_DEPTH_TYPE;
typedef struct StaticTask_t { void* opaque; } StaticTask_t;
typedef struct StaticSemaphore_t { void* opaque; } StaticSemaphore_t;
#define configSUPPORT_STATIC_ALLOCATION 1
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 1
#define INCLUDE_vTaskDelete 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define configNUMBER_OF_CORES 2
#define configMAX_PRIORITIES 25
#define configMINIMAL_STACK_SIZE 128U
#define configTICK_RATE_HZ 1000U
#define portBYTE_ALIGNMENT 16
#define portMAX_DELAY UINT32_MAX
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
#define tskIDLE_PRIORITY 0U
#define pdMS_TO_TICKS(value) ((TickType_t)(value))
#if defined(ESP_PLATFORM)
#define tskNO_AFFINITY ((BaseType_t)0x7FFFFFFF)
#else
#define tskNO_AFFINITY ((BaseType_t)-1)
#endif
#define taskYIELD() fakeTaskYield()
#ifdef __cplusplus
extern "C" {
#endif
void fakeTaskYield(void);
#ifdef __cplusplus
}
#endif

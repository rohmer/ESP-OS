#pragma once

/* Loaded by FreeRTOSConfig.h, before TaskHandle_t/TCB_t exist. Do not include
 * FreeRTOS headers here. Macro operands resolve inside the kernel source. */
#include <stdint.h>

#if defined(traceTASK_CREATE) || defined(traceTASK_SWITCHED_IN) || defined(traceQUEUE_CREATE)
#error "ESP-OS trace cannot share FreeRTOS hooks with another trace provider"
#endif

#ifdef __cplusplus
extern "C" {
#endif
void espos_trace_hook_task(uint16_t type, uintptr_t task, const char *name,
                           uint32_t priority, int64_t value);
void espos_trace_hook_block(uintptr_t queue, int64_t value, const char *reason);
void espos_trace_hook_queue(uint16_t type, uintptr_t queue, int64_t value,
                            const char *name);
extern const char espos_trace_reason_delay[];
extern const char espos_trace_reason_until[];
extern const char espos_trace_reason_send[];
extern const char espos_trace_reason_receive[];
#ifdef __cplusplus
}
#endif

#if CONFIG_FREERTOS_SMP && configNUMBER_OF_CORES == 1
#define ESPOS_TRACE_CURRENT_TCB pxCurrentTCB
#else
#define ESPOS_TRACE_CURRENT_TCB pxCurrentTCBs[portGET_CORE_ID()]
#endif
#define ESPOS_TRACE_TASK(t, p, v) espos_trace_hook_task((t), (uintptr_t)(p), (p)->pcTaskName, (uint32_t)(p)->uxPriority, (v))
#define traceTASK_CREATE(p) ESPOS_TRACE_TASK(1, p, (p)->uxPriority)
#define traceTASK_DELETE(p) ESPOS_TRACE_TASK(2, p, 0)
#define traceTASK_SWITCHED_IN() ESPOS_TRACE_TASK(3, ESPOS_TRACE_CURRENT_TCB, 0)
#define traceTASK_SWITCHED_OUT() ESPOS_TRACE_TASK(4, ESPOS_TRACE_CURRENT_TCB, 0)
#define traceMOVED_TASK_TO_READY_STATE(p) ESPOS_TRACE_TASK(5, p, 0)
#define traceTASK_PRIORITY_SET(p, v) ESPOS_TRACE_TASK(12, p, v)
#define traceTASK_DELAY() espos_trace_hook_block(0, (int64_t)xTicksToDelay, espos_trace_reason_delay)
#define traceTASK_DELAY_UNTIL(v) espos_trace_hook_block(0, (int64_t)(v), espos_trace_reason_until)
#define traceTASK_SUSPEND(p) ESPOS_TRACE_TASK(6, p, -1)
#define traceQUEUE_CREATE(p) espos_trace_hook_queue(10, (uintptr_t)(p), (int64_t)(p)->uxLength, 0)
#define traceQUEUE_DELETE(p) espos_trace_hook_queue(11, (uintptr_t)(p), 0, 0)
#define traceQUEUE_REGISTRY_ADD(p, n) espos_trace_hook_queue(10, (uintptr_t)(p), -1, n)
#define traceQUEUE_SEND(p) espos_trace_hook_queue(7, (uintptr_t)(p), (int64_t)(p)->uxMessagesWaiting, 0)
#define traceQUEUE_RECEIVE(p) espos_trace_hook_queue(8, (uintptr_t)(p), (int64_t)(p)->uxMessagesWaiting, 0)
#define traceQUEUE_SEND_FROM_ISR(p) traceQUEUE_SEND(p)
#define traceQUEUE_RECEIVE_FROM_ISR(p) traceQUEUE_RECEIVE(p)
#define traceBLOCKING_ON_QUEUE_SEND(p) espos_trace_hook_block((uintptr_t)(p), -2, espos_trace_reason_send)
#define traceBLOCKING_ON_QUEUE_RECEIVE(p) espos_trace_hook_block((uintptr_t)(p), -3, espos_trace_reason_receive)

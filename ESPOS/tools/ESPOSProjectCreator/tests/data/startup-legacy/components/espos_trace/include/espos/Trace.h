#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Enabled builds start recording automatically during SDK initialization.
 * start is idempotent while recording; starting after stop begins a new session.
 * These control/export functions must be called from normal task context. */
esp_err_t espos_trace_start(void);
void espos_trace_stop(void);
bool espos_trace_is_running(void);

/* ISR-safe marker; label is copied, truncated to 23 complete UTF-8 bytes.
 * No allocation, logging, or FreeRTOS API is used in capture callbacks. */
void espos_trace_user(const char *label, int64_t value);

/* Stops recording, then writes the retained snapshot to stdout as @ETR lines.
 * Capture remains stopped. The live worker, if present, is serialized with it. */
esp_err_t espos_trace_dump_console(void);

/* Starts one low-priority console drain worker; idempotent. The worker is also
 * started automatically at app_main when CONFIG_ESPOS_TRACE_STREAM is enabled. */
esp_err_t espos_trace_start_streaming(void);

#ifdef __cplusplus
}
#endif

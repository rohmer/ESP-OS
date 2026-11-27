# ESP-OS cron scheduler

Built into every ESP-OS profile. A core-0 dispatcher starts at boot with default
priority 20; lower-priority workers execute recurring callbacks. Supports
elapsed seconds, minutes, hours, days and weeks, plus UTC weekly/monthly rules.

Include [`espos/CronScheduler.h`](include/espos/CronScheduler.h). The documented
API provides scheduling, pause/resume, cooperative stop, idle waits, removal,
job snapshots and service inspection. See the
[complete guide](../../docs/cron-scheduler.md) and
[example application](../../examples/cron/main/main.cpp).

The portable [`CronSchedule`](include/espos/CronSchedule.h) helpers have native
tests in `tests/native`; firmware runtime and boot behavior are checked with
ESP-IDF and QEMU. Calendar rules require the application to set the wall clock.

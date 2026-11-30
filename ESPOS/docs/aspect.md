# Aspect application lifecycle

Aspect runs a dependency graph of modules and readiness groups in one
application-owned FreeRTOS worker. It is useful when storage, networking,
services and UI modules need predictable startup and reverse shutdown.
See [source/license](../components/aspect/README.md) and the
[complete example](../examples/aspect/README.md).

Both ESP-OS profiles use Aspect for their built-in
[startup graph](startup.md). Applications can also create independent
controllers: declare `PRIV_REQUIRES aspect` (or `REQUIRES` when exposing its
types in public headers). Its task is separate from the built-in cron
dispatcher and from the cooperative TaskScheduler API.

## Define modules and dependencies

```cpp
#include <Aspect.h>
Aspect lifecycle; // Keep alive through end(); captured modules must outlive it.
auto initialized = lifecycle.init();
if (!initialized) return;

auto storage = lifecycle.add("storage", init_storage, deinit_storage);
auto network = lifecycle.add("network", init_network, deinit_network)
    .depends("storage").start(start_network, stop_network);
auto link = lifecycle.addGroup("link").depends("network")
    .condition(link_is_up, 15000).conditionPollInterval(100);
auto service = lifecycle.add("service", init_service, deinit_service)
    .depends("link").start(start_service, stop_service);
if (!storage || !network || !link || !service) return;
if (!lifecycle.start()) return;
// Continue the application while the worker runs the graph.
```

Callbacks can return `void`, `bool`, or `AspectResult`. Void means success;
false becomes `CallbackFailed`; returning an explicit result provides a status
and message. Empty callables and null function pointers are rejected. A callback
must not throw. Names must be nonempty and unique; dependencies are named nodes
or groups. `depends({"storage", "network"})` adds several prerequisites.

Builders retain their registration result. Check the builder's boolean value
or `result()` after chaining. Builders borrow the controller and must not outlive
it. Missing dependencies and cycles are checked when
starting. A rejected graph has not run lifecycle callbacks. The implementation
uses bounded, iterative graph validation rather than recursion proportional
to the dependency-chain length.

There are **two waves**:

1. Initialize all eligible steps, respecting dependencies on other steps.
2. Evaluate readiness groups and run start callbacks as prerequisites become
   ready. A step without a start callback becomes ready when its dependencies
   are ready.

A dependency on a group gates the second wave. It does **not** postpone that
step's init callback. Put work that needs an active network/link in `start`,
and use `init` to prepare objects/resources that do not require that gate.

A group with no condition represents a dependency bundle; a group with a
condition polls until that condition is true or its timeout expires. Conditions
must return promptly. `.condition(callback)` uses the configured default timeout;
`.condition(callback, 0)` explicitly disables that group timeout.

## Optional failures, rollback and cleanup

`.optional()` permits a module/group to fail without automatically failing the
whole graph. An optional dependent of a failed prerequisite is skipped. A
required node depending on that failed prerequisite still fails; optional does
not make unavailable services usable.

Required failures stop forward progress and roll back successful work. Stop
callbacks run in reverse successful-start order, then deinit callbacks run in
reverse successful-init order. Initialization that succeeds but exceeds its
timeout is still recorded for cleanup. The same applies to a successful but
late start callback. Optional late-success paths also clean up acquired state.

If an init/start callback explicitly reports failure after acquiring partial
resources, that callback must release its own partial acquisition before
returning failure. Aspect can only automatically unwind stages it knows
completed successfully.

Stop/deinit failures and late returns are reported through `onChange()` error
events while remaining cleanup continues. `end()` succeeding means the worker
was retired; it does not prove every user cleanup callback succeeded. Collect
teardown errors from the observer when the application needs that distinction.

## Control and state

| Function | Behavior |
| --- | --- |
| `init(config)` | Validate/reserve storage, create the worker and wait for it to enter its idle loop; does not run module callbacks |
| `start()` | Validate the graph if needed and request asynchronous boot; success means the request was accepted |
| `stop()` | Request cooperative reverse cleanup; returns before shutdown finishes |
| `pause(reason)` | Request a pause before the next lifecycle action or group poll; copies the reason into bounded storage |
| `resume()` | Clear the pause request and wake the worker |
| `isPaused()` | Read the requested pause flag |
| `state()` | Inspect the current state |
| `getDiagnostics()` | Snapshot node counts, lifecycle counts, state and task-memory information |
| `end(timeoutMs)` | Request shutdown and join/delete the worker; default 5,000 ms, zero waits without a deadline |

States are Idle, Booting, Starting, Ready, Paused, Stopping, Deinitializing,
Stopped, Failed and Ended. A request can be consumed quickly enough that a caller
never observes intermediate states. Poll state with a bounded application wait
or use notifications rather than assuming `start()` blocks until Ready.

After the first accepted start, registration is closed. A successfully stopped
graph can be restarted using the same registration. Pause remains requested
across stop/restart until `resume()` clears it. A required runtime failure leaves
Failed; inspect its notification and use `start()` for a manual retry of the
same closed graph when appropriate. There is no automatic retry. Ended is
terminal for that instance.

Initialization and destruction must be externally serialized with all users.
Normal controls/inspection may be called concurrently. Concurrent join attempts
are guarded; do not assume multiple callers own teardown. `end()` called from
an Aspect callback returns Busy. Destroying the Aspect owner from its own
worker aborts rather than freeing a live task stack or leaking the controller.

If `end()` times out, the owner and callbacks remain alive: allow cooperative
work to finish and retry joining. Do not free captured resources on a timed-out
join. The destructor waits for cooperative retirement, so a callback that never
returns can prevent destruction from completing.

All APIs run in task context, not ISR context. An ISR should signal an
application task, which can then request an Aspect operation.

## Timeouts and scheduling

All public time values are milliseconds; stack sizes/high-water marks are
bytes. Callbacks execute sequentially on the Aspect worker. A callback timeout
is detected **after the callback returns**, so it is not a hard execution limit.
Do not place unbounded loops or blocking waits in a callback.

Group polling uses monotonic elapsed time and interruptible FreeRTOS waits.
Processed pause intervals do not consume the group's wait budget. Notification
interruptions do not charge an entire nominal poll interval. Millisecond-to-tick
conversion rounds waits up to at least one tick, avoiding a tight loop on
100 Hz configurations, and avoids multiplication overflow for large intervals.

Node-specific overrides are `initTimeout`, `startTimeout`, `stopTimeout`,
`deinitTimeout`, group `condition(callback, timeoutMs)` and
`conditionPollInterval`. Zero disables a timeout; a zero polling interval is
normalized to 1 ms and then at least one tick. Measure callback stack use on
the actual target.

## Configuration and Grasp memory

| Field | Default / meaning |
| --- | --- |
| `memory.allocation` | Grasp Default; graph records, names and dependency arrays |
| `memory.taskStack` | Grasp Internal; optional alternate placement subject to SDK support |
| `stackSizeBytes` | 4,096; port minimum/alignment through a 1 MiB hard maximum; size for the callback workload |
| `priority` | 1; below `configMAX_PRIORITIES` |
| `coreId` | `tskNO_AFFINITY`, translated to the Grasp task API's sentinel |
| `taskName` | `"aspect-task"` |
| `maxNodes` | 32, configurable 1..256 |
| `maxDependenciesPerNode` | 8, configurable 1..256 |
| Default init/start/stop/deinit/group timeouts | 30,000 ms each; zero disables |
| `conditionPollIntervalMs` | 100 ms; zero is normalized to 1 ms / at least one tick |

Limits reserve graph backing storage before execution. Increase them with a
realistic RAM budget; the maximum settings are bounds, not a recommendation.
The controller, task control block, recursive-mutex control storage and shared
observer slots remain internal. Graph/stack placement use [Grasp](memory-management.md); external
task stacks also need the appropriate SDK configuration and cache-access rules.

Controller/mutex creation failures return OutOfMemory; checked worker-resource
failures return TaskCreateFailed. Graph strings, vectors and shared observer
slots use Grasp's STL allocator. An allocation failure there throws
`std::bad_alloc` with exceptions enabled or aborts without exceptions. Do not
treat every allocation failure as recoverable through `AspectResult`.

Callbacks remain `std::function`. Large captures, callback copies and objects
inside a capture can allocate under their own standard-library/user allocator
contracts. Prefer small captures referencing longer-lived modules. The library
pre-reserves graph execution backing; it does not promise zero heap traffic for
arbitrary callables or observer replacement during execution. Avoid global
allocation overrides.

## Events, diagnostics and lifetime

`onChange(callback)` receives an `AspectChange` with state, node type/name,
phase flags, result and elapsed duration. `onReady(callback)` signals readiness;
`onFailed(callback)` reports a required startup failure. Set handlers before
starting. Replacing/clearing them is synchronized, and a snapshot keeps the
currently executing handler alive through its invocation.

Event text pointers are borrowed for the callback invocation. Copy text before
queuing it for later use. Event messages/pause reasons use bounded snapshots
and can be truncated to 191 characters. User-returned result messages must point
to valid text, such as a string literal. Inspect `state()` for final Ended;
there is not a corresponding onChange event for every possible state write.

Diagnostics include node/initialized/started/ready/failed/skipped counts,
boot/rollback/change counts, worker stack high-water mark captured on worker
exit, current state,
requested stack placement, observed stack region and graph placement. Values
are snapshots rather than a promise that asynchronous work has finished.

Captured modules must outlive the Aspect owner through completed shutdown.
For local objects, construct the modules first and the Aspect owner afterward,
so reverse C++ destruction retires the worker before destroying its resources.
Do not return from `app_main` with callbacks capturing locals unless ownership
is deliberately transferred to longer-lived storage.

## Testing and provenance

The source checkout's `components/aspect/tests/README.md` documents native
state-machine/graph/race tests and the actual ESP32 firmware suite. The native
FreeRTOS port simulates scheduling for repeatable tests; it is not a production
desktop runtime or proof of board timing. Firmware checks and build-only target
checks are recorded separately.

The derivative baseline, original hashes and MIT attribution are recorded in
`components/aspect/UPSTREAM.json` and `LICENSE.md`. The public API uses Aspect
names only and does not alias the former library name.

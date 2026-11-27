# ESP-OS Trace

An LVGL 9.6 desktop viewer for ESPOS task scheduling and application events.
The source supports Windows with the native LVGL Win32 backend and Linux/macOS
with SDL2. It reuses Project Creator's maintained desktop and serial backends.

## Build and launch

On Windows, install Visual Studio's C++ desktop workload, CMake 3.24+ and Ninja.
From the workspace root:

```powershell
./ESPOS/tools/ESPOSTrace/scripts/build.ps1
./ESPOS/tools/ESPOSTrace/scripts/run.ps1 --demo
```

The normal executable is `ESPOS/build/espos-trace/bin/ESPOSTrace.exe`.
`-LvglDirectory <existing-lvgl-9.6-source>` avoids the initial pinned LVGL
download. `-CoreOnly` builds the parser/model tests without a desktop backend.

On Linux/macOS, install a C++17 compiler, CMake and SDL2 development files:

```sh
cmake -S ESPOS/tools/ESPOSTrace -B ESPOS/build/espos-trace -DCMAKE_BUILD_TYPE=Release
cmake --build ESPOS/build/espos-trace --parallel 4
ctest --test-dir ESPOS/build/espos-trace --output-on-failure
ESPOS/build/espos-trace/bin/ESPOSTrace --demo
```

## Viewing a capture

Use **Open** to load an ESP-OS `.etrace` file or a saved serial log. On
Windows, Open/Save use native file dialogs; on other platforms, enter a path in
the file field before choosing Open/Save. **Save** writes the retained trace
records, without the unrelated ESP console output.

The timeline has one lane per CPU/task pair. Colours identify tasks; grey bars
are idle execution. Red lines mark lost-event boundaries, and gold lines mark
application events. **Zoom**, **Fit** and the left/right buttons change the
visible range. The task filter and **Hide idle** change the displayed lanes;
**Markers** shows or hides the gold application-event lines.
Click a run to inspect its duration, or drag across the timeline to measure an
interval. Event-table rows open the event details below the tables.

CPU statistics describe the visible time range, across all tasks. Each CPU
reports its known coverage as well as busy percentage: missing scheduling data
is not counted as idle or inferred as a continuously running task. Task share
is measured against the available time across all CPU cores. Filters change
the displayed tasks, while the per-core summary retains the full context.

The event table shows at most the latest 100 events in the visible range.
Rendering creates drawing commands only for visible task lanes; it does not
create an LVGL widget for every recorded event. At broad zoom levels, very large
traces use limited visual detail; zoom in to inspect shorter intervals.

**Demo** is an explicitly simulated capture for exploring the interface. It
does not represent measurements from a connected device.

## Live QEMU capture

Project Creator can open ESP-OS Trace beside the emulated application. The
QEMU build must have the trace recorder and console streaming enabled. The
viewer receives the same guest UART events while the application keeps running;
QEMU's normal console output and display/touch window remain available.

For a separately built project, start QEMU and the viewer together from the
workspace root:

```powershell
python ./ESPOS/tools/qemu/run.py --project C:/projects/my_espos --trace-viewer ./ESPOS/build/espos-trace/bin/ESPOSTrace.exe
```

The default QEMU trace port is **45678**. Opening the viewer by itself prefills
the saved Project Creator trace port, or 45678 when no valid setting exists,
and waits for **Connect QEMU**. Project Creator's trace-port setting can change
it; its automatic viewer launch connects to the same selected port. Standalone
launch reads the same preferences file without modifying it.
`--qemu-default-port PORT` prefills a custom port without connecting. An explicit
`--qemu-port PORT` takes precedence and connects immediately, regardless of
argument order.

To attach manually, start the runner with `--trace-port 45678` and choose
**Connect QEMU**, or launch `ESPOSTrace.exe --qemu-port 45678` to connect
immediately. For a custom port, use the same number in both the runner and the
viewer, for example `--trace-port 45679` and `--qemu-port 45679`. A port of
`0` on the runner selects a free port and prints it in the console; enter that
printed port in the viewer when attaching manually. The relay
listens only on loopback, preserves a bounded startup history for late attach,
and accepts multiple viewers without consuming the physical serial port.

**Follow live** keeps the timeline at the latest events. Turn it off to inspect
earlier execution while capture continues. **Disconnect** releases the selected
live source and retains the captured events for inspection and saving. A closed
QEMU connection likewise leaves its timeline available; reconnect starts a new
viewer capture. Saving during capture writes the records retained at that time.

QEMU uses the same bounded receive queue, event retention and loss reporting as
serial capture. A slow viewer cannot block the emulated UART indefinitely: the
runner disconnects a client that exceeds its pending-byte limit and reports the
reason in the console. Reconnect to resume receiving.

## Serial capture

Enable ESPOS tracing and console streaming in the generated project's Trace
settings. Select the corresponding port and console baud rate in the viewer,
then choose **Connect**. Port selection and `--serial-port`/`--baud` prefill the
controls without opening a connection. **Disconnect** releases the port.
Another serial monitor must release the port before the viewer connects.
The initial baud rate is 115200, matching the normal ESP-IDF console setting;
use a higher rate only after configuring the same rate in the firmware.

The receiver accepts partial lines and normal ESP logs interleaved with trace
records. Serial chunks are buffered on a worker thread and parsed on the UI
thread. The receive queue is capped at 2 MiB, and the model retains at most
250,000 events by default. Device overwrites, device object drops, missing
sequences, host eviction and receive-buffer drops are displayed separately.
Ring overwrites describe recorder buffer reuse; missing sequences identify gaps
in the imported stream, so those two counts can differ.
Capture throughput depends on the chosen console baud rate; these counters
remain visible when a slow link cannot keep up.

The initial format is the documented ESP-OS `@ETR` version 1 stream. Timestamp
resolution is one microsecond. This application does not currently import
Percepio `.psf` or SEGGER SystemView files, and is not a Tracealyzer-compatible
decoder. The independent model/import layer allows additional formats later.

## Verification

```powershell
./ESPOS/tools/ESPOSTrace/scripts/run.ps1 --headless --demo --smoke-test --screenshot ./ESPOS/build/trace-demo.bmp
./ESPOS/tools/ESPOSTrace/scripts/run.ps1 --headless --trace ./capture.etrace --screenshot ./ESPOS/build/trace-capture.bmp
./ESPOS/tools/ESPOSTrace/scripts/run.ps1 --headless --qemu-port 45678 --capture-seconds 3 --min-events 20 --smoke-test --screenshot ./ESPOS/build/trace-live.bmp
```

Model tests cover parsing, chunked input, scheduling reconstruction and loss
handling. The viewer smoke test exercises timeline zoom, fitting and idle
filtering. Socket tests exercise partial records, EOF, reconnect, cancellation
and connection failures. Timed live checks require actual received events;
they do not substitute demo data. Serial hardware acquisition and real board timing remain separate
from headless desktop checks.

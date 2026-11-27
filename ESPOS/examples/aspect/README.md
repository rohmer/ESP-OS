# Aspect example

This complete ESP-IDF example initializes storage/network/service objects,
waits for a virtual link group before starting the service, pauses/resumes,
stops, restarts and explicitly retires the worker. The
[Aspect guide](../../docs/aspect.md) explains its two-wave dependency semantics.

Activate ESP-IDF 6.1, then:

```sh
cd ESPOS/examples/aspect/firmware
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

Select the real processor and board configuration before flashing. No networking
driver or physical storage is started: the modules are small state/logging
demonstrations. The graph's configuration uses an 8 KiB worker stack and bounded
state waits. Look for `ASPECT_EXAMPLE_OK` after both boot cycles and shutdown.

The modules are declared before the local Aspect owner. `app_main` waits for
successful `end()` before returning; their captured references therefore remain
valid throughout worker execution and cleanup. Error returns still destroy the
Aspect owner before the captured modules. Callbacks do not throw and promptly
return a result. Real modules must release partial acquisitions themselves when
reporting init/start failure.

The native test port and firmware tests are described in source-checkout
`components/aspect/tests/README.md`. They exercise additional failure,
concurrency, timeout and rollback cases. Project Creator copies this example
and the production component into exports while omitting test workspaces.

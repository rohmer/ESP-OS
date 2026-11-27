# LwM2M examples

These examples use the [ESP-OS LwM2M client](../../docs/lwm2m.md) and an external
LwM2M server. Start with the [secure native example](secure_native/README.md) or
[secure ESP-IDF example](secure_esp_idf/README.md) for DTLS/PSK, bootstrap and
durable restart. The older examples below explicitly enable **NoSec** for
isolated test environments.
Use a unique endpoint name for each active device. No example contacts a
public server automatically.

The shared [CounterModel](common/CounterModel.h) uses fixed application storage
and exposes demonstration object `/10250/0`:

| Resource | Type | Operation |
| --- | --- | --- |
| 0 | Integer counter | Read/write, range 0 through 1,000,000 |
| 1 | String label | Read/write, up to 64 bytes |
| 2 | Increment counter | Execute, empty arguments |
| 3 | Boolean enabled | Read/write |
| 4 | Floating-point temperature | Read/write, -100 through 150 |
| 5 | Opaque bytes | Read/write, up to 64 bytes |

Callbacks set notification flags; the application flushes them after `poll()`.
The model owns callback data until client teardown. Its object definition is a
test model rather than an assigned standard object.

## Native

```sh
cmake -S ESPOS/examples/lwm2m/native -B ESPOS/build/lwm2m-example -G Ninja
cmake --build ESPOS/build/lwm2m-example
ESPOS/build/lwm2m-example/lwm2m_example 127.0.0.1 5683 espos-example 30
```

The executable takes `HOST PORT ENDPOINT [SECONDS=10]`, services requests for
that duration, queues an explicit registration update, then deregisters and
waits for acknowledgement. Successful completion prints `LWM2M_EXAMPLE_OK`
with the final counter, execute count and peak budgeted memory. Windows adds
`.exe` to the executable name. Run inside your configured C++ build environment.
Both examples configure 32 duplicate-cache entries and a 128 KiB budget for
interactive management; see the API guide for the smaller library defaults.

## ESP-IDF

See the [SDK example](esp_idf/README.md). It uses the SDK network helper, reads
the server and endpoint from menuconfig, reports memory use, and performs
acknowledged deregistration. No user project settings or board flash are changed
by building the example.

The [independent wire test](../../components/lwm2m/tests/wire_interop_test.py)
launches the native example on IPv4 loopback. An optional Eclipse Leshan test
uses an independent management server. See [tests](../../components/lwm2m/tests/README.md).

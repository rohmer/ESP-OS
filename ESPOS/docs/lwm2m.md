# LwM2M device client

The [`lwm2m` component](../components/lwm2m/README.md) supplies a C++20 device
client around a pinned Eclipse Wakaama engine. It registers one management
server using a preprovisioned or bootstrapped account, exposes application
resources, services management requests, and sends Observe notifications.
**DTLS 1.2 with PSK authentication** protects secure sessions. It creates no
background task. See [DTLS and bootstrap provisioning](lwm2m-security.md) for
the secure startup flow, persistent credentials and complete examples.

## Include in a build

In Project Creator select **Libraries → LwM2M**, then generate or regenerate the
project. Grasp is selected automatically. The choice is saved in settings, YAML
and generated metadata. Wi-Fi remains an independent choice; the application
owns network initialization and service startup.

The selected build enables the SDK's TLS 1.2, DTLS, PSK and CCM support. Regenerate
an older project to back up its SDK configuration and apply the new defaults.
Regeneration upgrades untouched LwM2M integration sources, including the first
release; customized library code must be merged explicitly before upgrading.
Application source and unrelated YAML settings are preserved. Native TLS
provider files follow their explicit pinned inventory; unlisted credential
files remain excluded from exports.

```yaml
libraries:
  lwm2m: true
```

CLI flags are `--lwm2m`, `--no-lwm2m`, and `--show-libraries`. Omitted LwM2M
settings default to false. Unmodified generated CMake wiring is upgraded on
regeneration; custom application wiring is preserved and may need a `lwm2m`
requirement. Custom application dependencies can retain a library when its
checkbox is off.

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "." REQUIRES lwm2m)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
```

For a native host, add `components/lwm2m` with `add_subdirectory()` and link
`lwm2m::lwm2m`. The component includes its own Wakaama CoAP implementation;
the separate ESP-OS CoAP library is not a dependency. ESP-IDF uses lwIP, SDK
time/random APIs, NVS and its Mbed TLS provider. Native hosts use Winsock/POSIX,
a file-store adapter and included Mbed TLS 3.6.8 sources. Both builds work
without configure-time downloads.

## Configure and service an isolated NoSec client

This plaintext example requires explicit opt-in. Use the
[PSK and bootstrap examples](lwm2m-security.md) for secure connections.

```cpp
#include <Lwm2m.h>
#include <lwm2m/UdpTransport.h>

lwm2m::UdpTransport transport; // Must outlive the client.
auto result = transport.open();
if (!result) return;
lwm2m::Endpoint server;
result = transport.resolve("192.0.2.10", 5683, server); // Replace with your server.
if (!result) return;

lwm2m::Config config;
config.endpointName = "espos-device-01"; // Unique at this server.
config.serverUri = "coap://192.0.2.10:5683";
config.allowInsecure = true; // Explicit NoSec opt-in for an isolated network.
lwm2m::Client client;
result = client.configure(transport, server, config);
if (!result) return;

// Repeatedly call from the application's serialized service loop/task.
result = client.poll(50);
if (!result && result.status != lwm2m::Status::Timeout) {
    // Handle failure; inspect result.status, result.message, result.coapCode.
}
```

`configure()` validates and copies strings, credentials and resource descriptors.
For PSK it authenticates a DTLS session within `handshakeTimeoutMs`; this occurs
outside the vendor-engine gate. NoSec configuration sends no traffic.
The first `poll()` starts registration; subsequent
polls service UDP, retransmissions, responses, registration maintenance and
resource callbacks. Check `registered()` or `state()` for acknowledgement.
An idle poll is not evidence that a registration has failed.

The resolved `Endpoint` is authoritative for actual I/O. `serverUri` is the
Security object URI and must name a `coap://` or `coaps://` authority whose port matches the
endpoint. The application resolves DNS and chooses the correct UDP address
family. URI paths, credentials, query strings, fragments and scoped IPv6 URI
syntax are rejected. `coaps://` requires PSK mode and an authenticated
`DtlsTransport`; `coap://` requires NoSec and `allowInsecure=true`.
There is no security-mode downgrade. The selected server endpoint is the only
accepted UDP peer. NoSec provides no cryptographic identity or confidentiality.

`updateRegistration(withObjects=false)` queues an explicit registration update.
`deregister()` queues deregistration; continue polling until `State::Stopped`.
Both operations are asynchronous. A successful queue operation is not a server
acknowledgement. `reset()` frees local state immediately without sending protocol
traffic or closing the borrowed raw socket; it releases a managed DTLS session.
Use it for failure recovery, then configure again. Destruction performs local
teardown too.

States are `Unconfigured`, `Configured`, `Registering`, `Registered`,
`Deregistering`, `Stopped`, `Failed`, and `Bootstrapping`. `lastResult()` retains the latest
operation result. Error results distinguish argument/format errors, memory or
capacity limits, transport failures, server rejection and session loss.
`AuthenticationFailed` reports failed security binding or TLS authentication;
a silent peer can instead produce a timeout. Both fail closed.

## Application resources

```cpp
struct Counter { std::int64_t value = 7; } counter;
auto read = +[](lwm2m::Path, lwm2m::Value& output, void* context) noexcept {
    output = lwm2m::Value::integer(static_cast<Counter*>(context)->value);
    return lwm2m::Result::success();
};
auto write = +[](lwm2m::Path, const lwm2m::Value& input, void* context) noexcept {
    if (input.asInteger < 0)
        return lwm2m::Result::failure(lwm2m::Status::InvalidArgument, "negative counter");
    static_cast<Counter*>(context)->value = input.asInteger;
    return lwm2m::Result::success();
};
const lwm2m::Resource resources[]{
    {{10250, 0, 0}, lwm2m::ValueType::Integer, read, write, nullptr, &counter}
};
result = client.configure(transport, server, config, resources);
```

Call `configure()` once for a client; reset it before reconfiguration. Object
10250 in the examples is a demonstration model, not a registered standard
object. Supply the same object definition to your management server.

`Value` factories are `integer(int64_t)`, `real(double)`, `boolean(bool)`,
`string(string_view)` and `opaque(Bytes)`. The declared resource type controls
wire conversion. Nonfinite floats, invalid UTF-8 strings and oversized byte
values are rejected. Resource IDs and instance IDs must be below 65535; custom
object IDs are 4 through 65534. IDs 0 through 3 are reserved for core objects.
Duplicate paths and invalid handler combinations are rejected.

A readable resource has a `ReadHandler`, a writable resource a `WriteHandler`,
and an executable resource an `ExecuteHandler`. Execute is exclusive with
read/write handlers. All handlers return a `Result`; `InvalidArgument` normally
maps to CoAP 4.00, `Unsupported` to 4.05, and capacity failures to 5.03. An
explicit error `coapCode` can supply an appropriate CoAP error response.

Descriptors are copied, while callback contexts and application data are
borrowed. **Read byte storage must remain valid after the callback returns
until the client copies it immediately afterward.** Return bytes from stable
application storage, not callback-local arrays. Write/execute byte spans are
borrowed only until that callback returns; copy retained values into application
storage. Callbacks run synchronously while servicing engine operations.

This profile accepts **single-resource writes**. Multi-resource writes are
rejected before application callbacks run, avoiding partial application updates.
Application object/instance creation/deletion and multi-instance resources are
not exposed. Object/instance reads and discovery enumerate configured resources.

After changing application state, call `notify({object, instance, resource})`
outside the callback, then continue polling. The engine handles the Observe
relationship and timing attributes. In the examples, callbacks set change flags
and the outer loop flushes notifications after `poll()` returns.

## Ownership and scheduling

Use one serialized owner per client and UDP socket. There is no built-in socket
demultiplexer. Client methods must not reenter any LwM2M client from a resource
callback; nested calls return `Busy`. Never destroy a client from any resource
callback. The vendor engine has process-global parser state, so an integration
gate serializes engine entry across all instances. Concurrent operations on a
different client can also return `Busy`; retry from its owning task. Destruction
waits for engine ownership and therefore must be done outside callbacks.

Callbacks should complete quickly. `poll()` processes at most
`maxDatagramsPerPoll` packets. Receive waits are bounded by the caller's timeout;
sends use `sendTimeoutMs`. Periodic polling is required for registration and
notification deadlines. The component does not create an ESP-OS cron job or
alter boot behavior.

## Defaults and memory limits

| Setting | Default |
| --- | --- |
| Server short ID | 1 |
| Registration lifetime | 300 seconds; accepted range 30 through 2,147,483,647 |
| Maximum UDP packet | 2,048 bytes |
| Maximum string/opaque resource value | 1,024 bytes |
| Maximum application resources | 32, configurable through 128 |
| Allocated-byte budget | 65,536 bytes |
| Allocated-block limit | 256 |
| Send deadline | 1,000 ms |
| Packets processed per poll | 16 |
| Duplicate-request cache | 8 entries, configurable through 32; 247-second retention |
| Placement | `PreferExternal`, with internal fallback |
| DTLS handshake deadline | 10,000 ms |
| Bootstrap procedure deadline | 60,000 ms |
| Bootstrap Finish replay grace | 2,500 ms |

The budget covers vendor allocations, descriptor/object/instance arrays, the
receive packet buffer and aligned integration allocation headers. The fixed
internal client implementation and Grasp provider overhead are additional.
Application state and OS/SDK socket/network storage are also outside this
budget. `memoryUsage()` reports used/peak bytes and blocks and allocation
failures for the budgeted storage. It is not a whole-system free-heap measurement.
DTLS scratch and wrapper state use Grasp outside that client budget. The TLS
provider and NVS/socket services retain their own allocator contracts. Account
for those separately when sizing an embedded application.

Duplicate handling reserves a maximum-packet-sized response slot per entry
before application callbacks can execute. Retained requests do not execute
callbacks again. Duplicate CON requests replay the cached acknowledgement;
duplicate NON requests are silently ignored. A full cache responds to CON
requests with 5.03 and drops NON requests before callbacks run, preserving
unexpired duplicate protection. The default admits eight
distinct management requests during the 247-second exchange lifetime; tune
the entries, packet capacity and memory budget for your management workload.
The examples use 32 entries and a 128 KiB budget to demonstrate many operations
within one short session.

Choose `Internal` for entirely internal budgeted storage or `RequireExternal`
when fallback is unacceptable. Check configuration and runtime results for
memory failures. No global `new`, `malloc` or libc random state is intercepted.
The Wakaama allocation hooks are scoped to the active client, and its PRNG uses
client-local state seeded from the platform.

## Protocol and source scope

The fixed profile is LwM2M **1.0 client**, UDP binding `U`, one management
server and one application-provided bootstrap root. Management supports PSK/DTLS
or explicitly opted-in NoSec. Security object 0 is not advertised or readable through the
management interface. Server object 1 and Device object 3 are supplied; device
identity strings and the optional reboot callback come from `Config::device`.
The application decides what a reboot command does. No automatic board reset
or flash erase is performed.

Plain text, opaque and LwM2M TLV representations are enabled. Client-initiated
bootstrap provisions one Security/Server account over an authenticated session;
see the security guide for supported fields and limits. Certificate/RPK modes,
DTLS 1.3, OSCORE, LwM2M server roles, JSON/SenML, composite operations, queue mode,
multiple management servers and firmware-update orchestration are outside this profile.
This integration does not claim LwM2M certification or complete support for
every optional object/resource in the specification.
Use an explicit CoAP Accept option when a particular representation is required;
an omitted Accept can select TLV even for a single resource.

The [source manifest](../components/lwm2m/UPSTREAM.json) records the final upstream
Wakaama commit and all 148 original file hashes. Its original BSD/EPL licenses
and third-party notices remain included. Wakaama was archived upstream in
September 2026. Integration-owned build overlays and configuration are kept
outside the original snapshot, with no configure-time network downloads.
[`WakaamaHardening.cmake`](../components/lwm2m/src/WakaamaHardening.cmake) builds
checked copies of block-transfer, registration and transaction code. These add
allocation-failure cleanup, transactional buffer growth, size/order guards and
pending-registration ownership release on cancellation or failed serialization.
[`WakaamaTlv.cmake`](../components/lwm2m/src/WakaamaTlv.cmake) builds a checked
TLV parser copy with a three-level hierarchy bound, complete-input validation
and rollback after allocation failures.
[`WakaamaMsvc.cmake`](../components/lwm2m/src/WakaamaMsvc.cmake) replaces three
C99 variable-length arrays in a build-local copy for MSVC. The overlays refuse to apply
when the expected upstream source patterns differ. The PRNG remapping header
is integration-owned too; original vendor files remain unchanged.

See the [examples](../examples/lwm2m/README.md),
[test instructions](../components/lwm2m/tests/README.md), and
[validation record](../components/lwm2m/tests/VALIDATION.md).

Primary protocol references:

- [OMA LwM2M 1.0.2 specification](https://www.openmobilealliance.org/release/lightweightm2m/V1_0_2-20180209-A/OMA-TS-LightweightM2M-V1_0_2-20180209-A.pdf)
- [CoAP, RFC 7252](https://www.rfc-editor.org/rfc/rfc7252)
- [Observe, RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- [Eclipse Wakaama source](https://github.com/eclipse-wakaama/wakaama)
- [Eclipse Leshan server](https://github.com/eclipse-leshan/leshan)

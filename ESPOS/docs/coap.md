# CoAP protocol library

[`components/coap`](../components/coap/README.md) provides a C++20 CoAP UDP
client, synchronous origin server, and caller-buffer binary codec. The code is
original ESP-OS code under MIT, with Grasp-owned fallible buffers and no C++
exception requirement. Protocol reference URLs are recorded in
[`SPECIFICATION.json`](../components/coap/SPECIFICATION.json).

## Include in an application

In Project Creator choose **Libraries → CoAP**, then **Generate** or
**Regenerate project**. CoAP automatically includes Grasp. Selections are saved,
previewed in YAML and checked against the project metadata before building.
Equivalent YAML and command-line selections:

```yaml
libraries:
  coap: true
```

```sh
ESPOSProjectCreator --generate --source ESPOS --output /path/to/projects --name sensor --coap
```

The option defaults to false. `--no-coap` disables its generated dependency.
Wi-Fi remains a separate option; the application initializes its network and
starts its chosen services. Custom application CMake dependencies are preserved
when regenerating and can retain a library independently of its checkbox.

ESP-IDF component:

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "." REQUIRES coap)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
```

Native CMake:

```cmake
add_subdirectory(path/to/ESPOS/components/coap coap)
target_link_libraries(my_application PRIVATE coap::coap)
```

The component depends on Grasp and, on ESP-IDF, lwIP/SDK timers/randomness.
Native builds use Winsock and CNG on Windows, or sockets and platform random
sources on POSIX. Socket/resolver resources use their provider's release APIs.
No process-global allocator is replaced and no third-party CoAP stack is needed
by production code.

## Client

```cpp
#include <Coap.h>
#include <coap/UdpTransport.h>

coap::UdpTransport transport; // Declare first: it must outlive the client.
auto result = transport.open(); // IPv4, ephemeral local UDP port.
if (!result) return;
coap::Endpoint peer;
result = transport.resolve("192.0.2.10", 5683, peer); // Replace with your server.
if (!result) return;
coap::Client client;
coap::ClientConfig config;
config.responseTimeoutMs = 15000; // Application deadline.
result = client.configure(transport, peer, config);
if (!result) return;
coap::UriOptions uri;
result = uri.parse("/temperature?unit=celsius");
if (!result) return;
coap::Request request;
request.method = coap::Code::Get;
request.options = uri.options();
coap::Response response;
result = client.request(request, response);
if (!result) { /* Timeout, Reset, Unsupported, NoMemory, transport failure, etc. */ return; }
if (!coap::isSuccess(response.code())) { /* Inspect the peer's 4.xx/5.xx reply. */ return; }
// response.payload() is a byte span, not a NUL-terminated string.
```

`request` is synchronous and permits one outstanding exchange (`NSTART=1`).
Set `Request::type=NonConfirmable` to send once without request retries. For a
body, assign a `Bytes` span to `Request::payload`; POST/PUT bodies may be binary.
Requests, option arrays, URI storage and body buffers must remain alive until
`request` returns.

`Result::status` describes the local exchange. A successful exchange can still
carry an application error such as `Code::NotFound`; inspect `Response::code()`
separately. Returned codes have helpers `codeClass`, `codeDetail` and
`isSuccess`. Unsupported response classes/extensions do not become success.

The client matches the source endpoint, token and applicable message ID. An
empty ACK stops request retransmission while the client waits for a separate
response. A separate CON response is acknowledged before delivery. After such
a response, call `client.poll(timeoutMs)` while idle to acknowledge old duplicate
CON replies. The client keeps up to **16** live response-MID records; it never
redelivers a duplicate as a new response. A CON with no retained context is
reset. `poll(0)` is nonblocking.

`Response` is move-only and owns the received datagram. Its body, token and
option views survive later requests/polls and transfer to the new owner when
moved; they expire when that owner is overwritten or destroyed. Moved-from
views are cleared. Invalid elective response options are omitted from the
returned option list. `ownedBytes()` reports retained datagram storage.

## Server

```cpp
void handler(const coap::Endpoint&, const coap::MessageView& request,
             coap::ResponseBuilder& reply, void*) noexcept {
    if (request.code != coap::Code::Get) {
        reply.setCode(coap::Code::MethodNotAllowed);
        return;
    }
    // A real application routes UriPath options and applies request semantics.
    reply.setCode(coap::Code::Content);
    (void)reply.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::TextPlain));
    (void)reply.setPayload(coap::bytes("22.3 C"));
}

coap::UdpTransport transport;
coap::UdpOptions options;
options.bindPort = 5683; // Empty bindHost accepts the selected interface family.
auto result = transport.open(options);
if (!result) return;
coap::Server server;
result = server.configure(transport);
if (!result) return;
while (true) {
    result = server.poll(handler, nullptr, 100);
    if (result.status == coap::Status::Timeout) continue;
    // Apply application policy to malformed/oversized packets or I/O failures.
    if (!result) { /* Log, continue, or stop as appropriate. */ }
}
```

The handler runs on the polling task and must finish promptly. Incoming message
views are valid only during the callback. `ResponseBuilder` copies supplied
option/payload bytes immediately, including stack-local data. Add options in
nondecreasing numeric order; `setContentFormat` adds option 12. Builder failures
are sticky and produce a cached 5.00 reply. An application can inspect
`reply.result()` to avoid further work after a capacity error.

The generic server supplies framing, duplicate protection and basic message
semantics. The handler owns routing, authorization, resource state, content
formats, ETags, conditional If-Match/If-None-Match behavior, Accept negotiation,
and resource discovery. If a critical option is not supported by a resource,
return `BadOption`; use `NotAcceptable` or `UnsupportedContentFormat` for the
corresponding resource policies. The native example implements `/hello`,
`/echo` and a `/.well-known/core` response.

CON requests receive piggybacked ACK responses; NON requests receive NON
responses. Duplicate CON requests replay the exact cached reply. Duplicate NON
requests are suppressed. Responses remain cached after a send failure, so a
retry does not repeat application effects. A reply buffer is reserved before
invoking the handler; lack of a cache slot or reply allocation produces 5.03
without invoking it. Malformed messages, unsupported critical options and
unsupported proxy/block options are handled before resource dispatch. Observe
requests receive an ordinary non-observing response; no subscription is kept.

## Bounds, timers and memory

| Setting | Default | Purpose |
| --- | ---: | --- |
| Client/server `maxDatagramBytes` | 1152 | Complete encoded datagram, including header, token, options and body; hard maximum 65507. |
| Client/server `maxOptions` | 32 | Hard maximum 32 decoded options. |
| Client `ackTimeoutMs` | 2000 | Base retry interval. |
| Client `ackRandomFactorPermille` | 1500 | Initial interval randomized from 1.0 to 1.5 times the base. |
| Client `maxRetransmit` | 4 | Extra transmissions after the initial CON send. |
| Client `responseTimeoutMs` | 247000 | Total application request deadline. |
| Client/server `exchangeLifetimeMs` | 247000 | MID/duplicate retention lifetime. |
| Server `duplicateEntries` | 8 | Retained request/reply slots; configurable 1–64. |
| Server `sendTimeoutMs` | 2000 | Bound on a server response write. |

The client doubles the retry interval after each retransmission. An
unacknowledged default CON exchange gives up after roughly 62–93 seconds;
an earlier application deadline can shorten it. Empty ACK and NON exchanges
wait until the configured response deadline. Use shorter-than-standard retry
parameters only in a controlled test environment with appropriate congestion
control. Runtime clocks must be monotonic; injected test clocks must share the
same time domain throughout an actor's lifetime. Reconfiguration cannot shorten
already-issued MID leases.

The server **does not evict live duplicate entries**. At defaults, eight new
requests can occupy all slots for about 247 seconds, and further requests get
5.03 until entries expire. Size the cache for expected request rate times
retention lifetime, within the 64-entry bound. This favors bounded RAM and
duplicate side-effect protection over throughput; the server is not a
high-throughput gateway. Cache expiry and resource limits are intentional,
observable backpressure, not a request to repeat a non-idempotent operation
with a new token/MID blindly.

Client storage includes an internal session object, two configured frame
buffers, bounded MID/duplicate records, and each externally retained response.
Server storage includes an internal session object, three frame/scratch
buffers, MID state and up to `duplicateEntries * maxDatagramBytes` of retained
reply buffers. Reply buffers are allocated as slots are used. Metadata/control
structures add overhead; these are not total RAM promises. Client responses
retain their actual datagram length. Frame storage defaults to internal RAM;
`responsePlacement` / `cachePlacement` default to `PreferExternal`, allowing
PSRAM with checked internal fallback. `RequireExternal` forbids internal
fallback. Client/configuration allocation failures return `NoMemory`; a failed
server reply-cache reservation instead produces 5.03 without invoking the
handler. Grasp failure never falls back to unchecked global allocation.

`reset` releases owned buffers and clears live response/duplicate state.
Reconfiguring a server also clears that state. Do not reset/reconfigure an
active endpoint during its exchange lifetime when duplicate operations could
matter; applications own idempotency and restart recovery. MID allocation uses
a bounded conservative bucket lease table and returns `ResourceLimit` instead
of reusing a live identifier after the 16-bit space is exhausted. A remote
reset or timeout does not prove whether a non-idempotent resource operation
already happened.

## Transport and concurrency

`UdpTransport` uses Winsock, POSIX sockets or ESP-IDF lwIP. Open with
`UdpOptions`, resolve a hostname/IP in the opened address family, and query
`localEndpoint` if using an ephemeral port. IPv6 uses `AddressFamily::IPv6` and
preserves the remote scope ID. Numeric bind addresses are accepted; name
resolution is separate and can block outside datagram I/O deadlines. Truncated
datagrams fail atomically and are never decoded as shortened messages. An empty
UDP datagram is a received zero-byte packet, not end-of-stream.

Use **one serialized actor per transport/socket**, with separate sockets for
client and server roles. Every operation and destruction needs the same owner
or external synchronization; concurrent operations on one actor/socket are not
supported. Transport and runtime are borrowed, must outlive their actor, and
are not closed by it. No worker task, automatic reconnect, listener, or network
initialization is created by selecting the library. Do not call from an ISR.

`DatagramTransport` and `Runtime` are replaceable interfaces for independent
peers, controlled clocks, tests or an application-supplied secure transport.
`systemRuntime()` uses OS random APIs on native hosts and `esp_fill_random` on
ESP-IDF. The application owns the SDK's entropy prerequisites; a different
platform policy can be provided through `Runtime`.

The supplied adapter is **unencrypted UDP**. It does not implement DTLS/coaps,
OSCORE or peer authentication. Matching source addresses/tokens is protocol
correlation, not cryptographic authentication. This initial profile also omits
multicast/group operations, proxying, server-deferred/separate response APIs,
Observe subscriptions, block-wise transfer sessions, and CoAP over TCP. The
codec can represent Observe/Block fields for inspection without implementing
those state machines.

## Codec and tests

`encodeMessage` and `decodeMessage` work in caller-owned buffers and preserve
datagram boundaries. `MessageView` borrows its encoded input. Options are
`OptionView{number, Bytes}` in nondecreasing numeric order. Integer helpers,
known-option validation, critical/unsafe/no-cache-key flags, and Block option
encoding helpers are available in `Codec.h`; they allocate no heap storage.
`UriOptions` has 1024 bytes and 32 options, supports relative path/query strings,
and percent-decodes each segment independently. `%2F` stays inside its segment;
it does not create an additional path separator. It does not parse a complete
URI, resolve a host, or accept fragments.

See the [test suite](../components/coap/tests/README.md) and
[examples](../examples/coap/README.md). Validation uses scripted loss/reorder
peers, malformed-input cases, real UDP sockets, an independent aiocoap wire and
network peer, sanitizers, and ESP-IDF/QEMU checks. Recorded evidence distinguishes
host/emulator results from physical-board/network validation.

Primary references: [RFC 7252](https://www.rfc-editor.org/rfc/rfc7252.html),
[Observe (RFC 7641)](https://www.rfc-editor.org/rfc/rfc7641.html), and
[block-wise transfers (RFC 7959)](https://www.rfc-editor.org/rfc/rfc7959.html).

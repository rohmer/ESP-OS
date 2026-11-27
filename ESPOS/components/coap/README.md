# CoAP for ESP-OS

Original C++20 **CoAP over UDP** client, synchronous server, and allocation-free
binary codec. Includes native Winsock/POSIX and ESP-IDF lwIP transport support.
Library-owned dynamic buffers use **Grasp**.

- [API and integration guide](../../docs/coap.md)
- [Native and ESP-IDF examples](../../examples/coap/README.md)
- [Tests and recorded validation](tests/README.md)
- [Specification references](SPECIFICATION.json) and [MIT license](LICENSE.md)

Supports GET/POST/PUT/DELETE, binary payloads/options, CON/NON requests,
retransmission/backoff, token/peer/MID matching, client-side separate responses,
and bounded server duplicate suppression. The server sends immediate
piggybacked ACK or NON responses and never re-runs a retained duplicate request.
It returns 5.03 when its duplicate cache is full. Defaults and capacity tradeoffs
are documented in the guide.

This initial unicast profile creates no background tasks and requires one
serialized owner per client/server/socket. It does not implement DTLS/coaps,
OSCORE, Observe subscriptions, block-wise transfer sessions, proxying,
multicast/group requests, or CoAP over TCP. Unsupported extensions are handled
explicitly; the UDP adapter provides no encryption or authentication.

Enable **Libraries → CoAP** in Project Creator; Grasp is selected automatically.
For component integration, use `REQUIRES coap` and `#include <Coap.h>`.
Native CMake exposes `coap::coap`. The checkbox supplies the library and does
not start Wi-Fi, a server, or client requests automatically.

# LwM2M for ESP-OS

C++20 **LwM2M 1.0 device client** with DTLS/PSK and bootstrap provisioning.
An ESP-OS facade supplies mandatory objects, application resource callbacks,
bounded Grasp ownership, and native/ESP-IDF transport adapters around the
physically included Eclipse Wakaama protocol engine.

- [API and integration guide](../../docs/lwm2m.md)
- [DTLS and bootstrap guide](../../docs/lwm2m-security.md)
- [Native and ESP-IDF examples](../../examples/lwm2m/README.md)
- [Tests and validation](tests/README.md)
- [Pinned source inventory](UPSTREAM.json)
- [Licenses and third-party notices](LICENSE.md)

Enable **Libraries → LwM2M** in Project Creator. Grasp is included automatically.
YAML uses `libraries.lwm2m: true`; applications use `REQUIRES lwm2m`,
`#include <Lwm2m.h>`, namespace `lwm2m`, or native CMake target `lwm2m::lwm2m`.
Selecting the library supplies code; the application starts networking and
services the client.

The profile has one management server, Security/Server/Device objects, typed
custom resources, registration updates, read/write/execute, discovery and Observe.
Secure sessions use **DTLS 1.2 PSK/AES-128-CCM-8**. Client-initiated bootstrap
stages one management account, commits it to caller-owned storage before acknowledging Finish,
then authenticates the management server. File and NVS adapters support restart.
NoSec remains an explicit opt-in; authentication failures never downgrade.

Certificate/RPK modes, DTLS 1.3, multiple management servers, dynamic application
objects and a firmware updater are outside this embedded profile. Factory
bootstrap credentials remain application-owned. This is not a claim of full
LwM2M certification.

The source is pinned to Wakaama snapshot `2026-05-26`, commit
`94ff56f77a2d24a5890e0e703809a47633aa7d4b`. Upstream archived that project in
September 2026. The snapshot and its 148 original files are retained unchanged;
builds need no network access. ESP-OS integration files are MIT; Wakaama and
Erbium retain their BSD license notices.
Recorded build-local overlays add allocation-failure guards and MSVC C99
portability; the API guide describes these separately from the original snapshot.
Native DTLS includes pinned **Mbed TLS 3.6.8** sources and their Apache-2.0 option;
ESP-IDF uses its SDK provider with a guarded EMS error-propagation backport when
needed. See [TLS provenance](TLS_UPSTREAM.json) and the security guide.

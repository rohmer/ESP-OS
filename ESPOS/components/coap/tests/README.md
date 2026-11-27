# CoAP test suite

Tests compile the production codec, client, server, runtime and UDP adapter.
See [the guide](../../../docs/coap.md), [examples](../../../examples/coap/README.md)
and [recorded validation](VALIDATION.md). The supported profile is unicast UDP
with synchronous server handlers; this suite is not protocol certification.

## Native builds

Use a C++20 compiler, CMake, Ninja and Python. No CoAP package is required for
the default suite. From the repository root:

```powershell
./ESPOS/components/coap/tests/run_native.ps1 -VcVersion 14.44 -Jobs 2
```

```sh
python3 ESPOS/components/coap/tests/run_native.py --jobs 2
python3 ESPOS/components/coap/tests/run_native.py \
  --build-dir ESPOS/build/coap-linux-asan --sanitizers --jobs 2
```

`--cmake`, `--ctest`, `--build-dir`, `--repeat` and the PowerShell equivalents
allow local tool selection. The Windows wrapper initializes its own compiler
environment. It does not install tools. Production code is compiled without
C++ exceptions; Release test assertions remain enabled. `results.xml` and
`Testing/Temporary/LastTest.log` in the selected build directory contain the
exact test outcomes. Keep separate build directories for platforms/configurations.

## Independent aiocoap checks

Install the **test-only** aiocoap package into a separate directory, then pass
that directory. The recorded run used aiocoap 0.4.17 on Python 3.11+; aiocoap is
not a production dependency and no test runner installs it automatically.

```sh
python3 ESPOS/components/coap/tests/run_native.py --aiocoap-path /path/to/test-packages
```

On Windows use `-AiocoapPath`. This enables two additional CTests:

- `coap_wire_oracle`: exact C++ datagrams compared with both aiocoap and an
  independent Python `struct` encoder, including extended option boundaries.
- `coap_independent_peer`: real loopback UDP in both directions, our native
  example against aiocoap client/server, including binary payloads, methods,
  NON, duplicate replay, critical-option rejection, ping Reset and delayed
  separate responses. It terminates only its own child server/clients and
  shuts down its owned async contexts/sockets.

The optional checks fail if requested dependencies are absent. Network peers
bind loopback only. They never contact a public server or reuse an existing
service. Source-port reservation races are reported as test failures rather
than overwriting another listener.

## Coverage

| Area | Checks |
| --- | --- |
| Codec | Headers/types/codes/token limits, integer encodings, option delta/length extensions, ordering/repeatability, known option lengths/UTF-8, binary payloads, capacities and truncations |
| Malformed data | Fixed-seed random datagrams plus structured mutations, invalid token/version/code/payload marker/options, decode/encode safety and roundtrip stability |
| Client | CON/NON, exact retry/backoff timing using injected clocks, Empty ACK/separate replies, source/token/MID correlation, Reset, entropy failure, ownership/moves and idle duplicate ACKs |
| Server | Piggyback/NON responses, duplicate replay/suppression, cache full/expiry, callback reentrancy, copied stack payloads, builder failures and unknown-critical/elective/unsupported option behavior |
| UDP | Real IPv4/IPv6 loopback, atomic truncation errors, zero-byte datagrams, source identity, nonblocking/deadline behavior, close/reopen and invalid endpoints |
| Allocation failure | Real Grasp ESP backend with a fake SDK heap; Pimpl/frame failures, owned response OOM, pre-handler cache reservation, partial-transport failures and repeated ownership cycles |
| Packaging | License/spec metadata, public headers, recursive local Markdown links and compilation of the canonical native example |

Fault tests replace only SDK heap functions; fixtures allocate independently
on the host. They use the actual Client/Server/Codec and Grasp allocation layer.
These tests do not prove physical PSRAM behavior. Tests use fake clocks for
retransmission/retention scenarios so normal checks do not wait minutes.

## Firmware

The [firmware fixture](firmware/main/main.cpp) runs the real codec/client/server
with an independent scripted datagram peer and actual Grasp/FreeRTOS storage.
It does not initialize a board network. The [runner](run_firmware.py) builds
with the installed ESP-IDF SDK and can run a finite owned S3 QEMU instance:

```sh
python ESPOS/components/coap/tests/run_firmware.py --target esp32s3
python ESPOS/components/coap/tests/run_firmware.py --target esp32p4 --build-only
```

Heap-cycle guards and compiled socket/randomness provider branches are included.
QEMU is stopped after the completion sentinel, including failure paths. See the
runner's `--help` for local paths and time bounds. Physical Wi-Fi/Ethernet I/O,
radio entropy prerequisites, PSRAM placement and long-running deployment tests
remain separate board validation. CoAP UDP does not provide DTLS/OSCORE security;
neither this suite nor the checkbox claims those features.

# CoAP examples

These examples use the ESP-OS CoAP **UDP** client/server profile. Production
code depends only on Grasp and the platform socket/network APIs. See the
[API guide](../../docs/coap.md) for retry behavior, memory limits, duplicate cache
sizing, ownership, and unsupported extensions. UDP is unencrypted; these
examples do not implement DTLS/coaps or authenticate clients.

## Native Windows / Linux

Requires a C++20 compiler and CMake 3.22+. From the repository root:

```sh
cmake -S ESPOS/examples/coap/native -B ESPOS/build/coap-example
cmake --build ESPOS/build/coap-example --config Release
```

Run the server in one terminal and a client in another. For single-configuration
generators the executable is directly in the build directory; Visual Studio
generators place it under `Release/`, with `.exe` on Windows.

```sh
coap_example server 5683 127.0.0.1
coap_example client 127.0.0.1 5683 GET /hello
coap_example client 127.0.0.1 5683 POST /echo "hello"
coap_example client 127.0.0.1 5683 PUT /echo "updated"
coap_example client 127.0.0.1 5683 DELETE /echo
coap_example client 127.0.0.1 5683 GET /.well-known/core
# Non-confirmable request (empty payload argument is intentional):
coap_example client 127.0.0.1 5683 GET /hello "" non
```

The server defaults to loopback, port 5683. Supply another numeric bind address
explicitly to accept network traffic; `::1` selects IPv6. Stop it with Ctrl+C.
The example has 16 duplicate slots retained for the default 247 seconds; if
filled, it returns 5.03 until entries expire. Restarting clears that state and
is only suitable here because these demonstration resources have no persistent
external side effects. It exposes `/hello`, a binary-capable `/echo`, and basic
resource discovery. Client command-line payloads are text; the API itself
accepts arbitrary binary spans. Response codes and payloads are printed, with
exit status 3 for remote 4.xx/5.xx results.

## ESP-IDF

The standalone application is in [`esp_idf`](esp_idf). Activate ESP-IDF 6.1,
then:

```sh
cd ESPOS/examples/coap/esp_idf
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p YOUR_PORT flash monitor
```

In **Example Connection Configuration**, choose and configure the SDK's Wi-Fi
or Ethernet connection helper for your board. In **CoAP example**, choose
client or server mode and the UDP port. Client mode requires a real peer host;
the placeholder deliberately refuses to connect. Server mode binds port 5683
on available IPv4 interfaces and implements GET `/hello`. For example, a
desktop client can request `coap_example client DEVICE_IP 5683 GET /hello`.

The application initializes NVS/networking through SDK APIs and does not erase
NVS on failure. Network/entropy setup is application-owned. The server polls
on `app_main`; the client performs one bounded GET and briefly polls for
duplicate separate responses. Both use 16 KiB main-task stack in the supplied
defaults. The library creates no background tasks and does not enable Wi-Fi
when selected in Project Creator. No physical-board network behavior is implied
by build-only or emulator validation.

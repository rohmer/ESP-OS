# ESPHome API examples

See [the API guide](../../docs/esphome-api.md) for Home Assistant setup, memory,
transport and ownership contracts. Both examples expose uptime and a demo relay
switch. The switch records a boolean; wire its callback to real hardware in your
application.

## Native

```sh
cmake -S ESPOS/examples/esphome_api/native -B build/esphome-api-example
cmake --build build/esphome-api-example --config Release
```

Set environment variable `ESPOS_ESPHOME_PSK` to a freshly generated 32-byte
base64 key and run `esphome_api_example`. The server binds **127.0.0.1:6053**
and stops with Ctrl+C. Pass `--plaintext` explicitly to test without encryption.
Change the bind address in the source to accept LAN clients. Use the same key
in Home Assistant; the example does not print it. The example MAC is local/demo
identity and must be unique among devices registered with your Home Assistant.

## ESP-IDF

Activate ESP-IDF 6.1.1 and run:

```sh
cd ESPOS/examples/esphome_api/esp_idf
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p YOUR_PORT flash monitor
```

In **Example Connection Configuration**, choose the network helper and enter
its settings. In **ESPHome API example**, enter a unique base64 Noise key. The
empty default fails before opening a listener. `sdkconfig` contains the example
key; application products should use their own credential provisioning/storage.
The example obtains a real device MAC, connects first, then polls the server in
`app_main` with an 8 KiB stack. It does not erase NVS on failure.

Wi-Fi initializes the ESP32 hardware entropy source. Ethernet with radios off
requires a platform-appropriate entropy source while generating handshake keys;
follow [ESP-IDF's RNG requirements](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/random.html).
The library does not enable the ADC entropy source automatically because the
application may own ADC peripherals.

These are standalone examples. Existing ESP-OS projects can instead use the
existing network startup and put the server/poll loop in an application task.
Selecting the library checkbox alone does not start a listener.

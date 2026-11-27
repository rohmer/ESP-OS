# ESP-IDF LwM2M client example

Use an initialized ESP-IDF environment and configure the standalone example:

```sh
idf.py -C ESPOS/examples/lwm2m/esp_idf -B ESPOS/build/lwm2m-example-idf set-target esp32s3
idf.py -C ESPOS/examples/lwm2m/esp_idf -B ESPOS/build/lwm2m-example-idf menuconfig
idf.py -C ESPOS/examples/lwm2m/esp_idf -B ESPOS/build/lwm2m-example-idf build
```

Under **LwM2M example**, set the server hostname/UDP port, unique endpoint name,
service duration and explicit NoSec opt-in for your isolated test network.
Under **Example Connection Configuration**, select the network and supply its
settings. Configure the same server short ID 1 at the management server.

The placeholder hostname and disabled NoSec flag intentionally prevent network
startup until configured. No NVS erase is performed on initialization errors.
The example uses a 24 KiB main stack, initializes the SDK's network helper,
exposes the shared counter model, prints memory/status every five seconds and
services requests. On completion it deregisters, waits up to three seconds for
acknowledgement, releases the client and disconnects the example network.

Flashing and physical network testing are separate operations. This example is
not an automatic Wi-Fi or LwM2M boot service in generated ESP-OS applications.
See [API and supported profile](../../../docs/lwm2m.md).

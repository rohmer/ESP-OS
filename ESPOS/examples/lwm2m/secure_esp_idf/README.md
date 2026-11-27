# ESP-IDF secure LwM2M example

This standalone example uses **DTLS 1.2 PSK**, a separate factory account and a
durable management profile. It exposes the shared [counter model](../common/CounterModel.h)
through [the LwM2M client](../../../docs/lwm2m.md).

## Configure and build

From an initialized ESP-IDF environment:

```sh
idf.py -C ESPOS/examples/lwm2m/secure_esp_idf -B ESPOS/build/lwm2m-secure-example set-target esp32s3
idf.py -C ESPOS/examples/lwm2m/secure_esp_idf -B ESPOS/build/lwm2m-secure-example menuconfig
idf.py -C ESPOS/examples/lwm2m/secure_esp_idf -B ESPOS/build/lwm2m-secure-example build
```

Under **Secure LwM2M example**, set a unique endpoint name, server host and UDP
port. Select the first-start mode:

- **DTLS bootstrap server**: authenticate the factory server, stage its Security
  and Server writes, commit a valid management profile on Bootstrap Finish,
  then authenticate and register with the provisioned management server.
- **Preconfigured DTLS management server**: authenticate the configured server
  with the factory credential pair, then persist that management profile.

The default mode is bootstrap. Port 5684 is the standard secure default; use
the actual bootstrap listener port when it differs, such as 5784 for a local
Leshan bootstrap server beside a management server. In preconfigured mode, set
the matching short server ID too. The service duration is 5 through 3600 seconds
after registration. Under **Example Connection Configuration**, configure the
board's network interface and credentials.

The supplied defaults enable TLS 1.2, DTLS, PSK key exchange and CCM, and use a
24 KiB main stack. Example client storage has a 128 KiB budget and 32 duplicate
cache entries. Crypto provider, SDK and application storage are additional.

## Factory account

The example reads **application-owned NVS** namespace `lwm2m_factory` in
`NVS_READONLY` mode. It expects two blobs:

| Key | Content |
| --- | --- |
| `identity` | Binary DTLS PSK identity, 1 through 128 bytes |
| `psk` | Binary PSK, 16 through 64 bytes |

It validates blob lengths before copying and clears temporary credential
buffers after the client/session makes its own copies. It never prints either
blob and never writes, creates or erases the factory namespace. The placeholder
host and missing/invalid factory data stop initial provisioning before the
network starts. A valid existing management profile can restore without the
factory account or factory hostname.

An operator-controlled factory process or separate provisioning application
can seed the blobs. This sample uses **public test credentials**; replace the
values for actual manufacturing. It is documentation code, not part of the
example's normal startup:

```cpp
#include <nvs.h>
#include <nvs_flash.h>
#include <esp_err.h>

void seed_test_factory_account() {
    // Handle initialization errors through the factory process's maintenance
    // policy. This example intentionally performs no automatic NVS erase.
    ESP_ERROR_CHECK(nvs_flash_init());
    constexpr unsigned char identity[]{'e','s','p','o','s','-','l','a','b'};
    constexpr unsigned char testPsk[]{
        0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,
        0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
    };
    nvs_handle_t handle{};
    ESP_ERROR_CHECK(nvs_open("lwm2m_factory", NVS_READWRITE, &handle));
    ESP_ERROR_CHECK(nvs_set_blob(handle, "identity", identity, sizeof(identity)));
    ESP_ERROR_CHECK(nvs_set_blob(handle, "psk", testPsk, sizeof(testPsk)));
    ESP_ERROR_CHECK(nvs_commit(handle));
    nvs_close(handle);
}
```

Configure the server with the exact same binary identity/key. An embedded NUL
is a byte, not an identity terminator. The example stores no compile-time PSK
and includes no default factory credential value in its executable.

## Restore and recovery

Management credentials use the separate NVS namespace **`lwm2m_demo`** through
`NvsProvisioningStore`. Startup checks storage before starting the network,
then calls `Client::restore()` first. Only `NotReady` from the initially empty
management store permits the selected factory path. A corrupt record, failed
authentication, resolution failure or other restore error stops the example;
it never retries with the factory account or plaintext automatically.

The example keeps the factory NVS account separate for a future **explicit**
rebootstrap chosen by the application/operator. A management profile can be
changed by a deliberate application recovery/provisioning operation; changing
the factory host in menuconfig does not override an existing profile. No
management/factory namespace or NVS partition is erased automatically.

During service it prints state, counter and budgeted memory, handles resource
commands/notifications, then deregisters and waits up to three seconds for an
acknowledgement. Socket/session cleanup and example-network disconnection follow.
Numeric IPv4 and IPv6 hosts are supported; the provisioned management server
must be reachable through the raw socket's selected address family.

## Storage and validation scope

Production credentials require the application's encrypted-NVS/flash policy.
Neither this example nor the NVS adapter enables encryption, provisions flash
encryption keys, or asserts that encryption is active. The profile CRC detects
corruption; it does not authenticate stored data or prevent rollback.

Building this example changes no board flash. Loading factory credentials,
flashing and physical network tests are separate deployment operations. The
example initializes NVS without an erase fallback and stops on initialization
errors. See the component's tests and validation record for host, SDK and
emulator evidence.

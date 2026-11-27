# Vault examples

The [Vault guide](../../docs/vault.md) describes the API, encoded record,
entropy requirements and error handling. Examples use C++20 and the local
Grasp dependency. No password database or network service is started.

## Desktop

From the workspace root:

```sh
cmake -S ESPOS/examples/vault/native -B ESPOS/build/vault-example
cmake --build ESPOS/build/vault-example --config Release
ctest --test-dir ESPOS/build/vault-example -C Release --output-on-failure
```

Run `vault_example` from the build directory (or `Release/vault_example.exe`
with a Visual Studio generator). The normal example uses the production
default cost 14. `--quick-test` explicitly selects cost 4 for the automated
example test; that reduced cost is for testing only.

The example hashes a demonstration password, accepts the right password,
rejects the wrong one, verifies cooperatively, and reads cost metadata. It
prints `VAULT_EXAMPLE_OK` on success. A successful result code alone is not
authentication: verification must also have `match == true`.

Windows uses the operating system's CNG implementation and random generator.
Other native builds require OpenSSL and the system thread library; Vault does
not download those during configuration.

## ESP-IDF

Activate ESP-IDF 6.1, then:

```sh
cd ESPOS/examples/vault/firmware
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

Select the actual target and board configuration before flashing. This small,
isolated example owns the entropy source briefly during early startup:
it enables the SDK entropy source, generates a salt through an explicit RNG
callback, then disables that source before the expensive hash/verify work.
It does this before starting RF, ADC or other conflicting peripherals.
Applications that already use those peripherals must supply an entropy callback
appropriate to their hardware configuration instead of copying that startup
sequence into a running subsystem.

The firmware uses the default production cost 14 and yields between cooperative
verification slices. Hash generation is synchronous and may take a noticeable
time on a microcontroller; the example runs it in its own background-priority
FreeRTOS task. Benchmark on the real target and select its stack size and cost
accordingly. Look for `VAULT_FIRMWARE_EXAMPLE_OK`.

In the source checkout, `components/vault/tests/README.md` describes firmware
tests using deterministic test-only entropy for reproducible vectors. Emulator
output is not evidence of physical entropy quality.

## Add Vault to an existing component

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "."
                       PRIV_REQUIRES vault)
```

```cpp
#include <Vault.h>
// Configure randomFill for ESP32 before calling hash() with a generated salt.
```

Project Creator includes Vault's source, license, provenance and examples in
application exports. Link it through the component dependency when needed;
adding the library does not alter an existing application's authentication.

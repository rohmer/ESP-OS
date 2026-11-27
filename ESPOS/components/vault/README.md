# Vault

Vault is a C++20 password-hashing library for ESP-OS/ESP-IDF and native desktop
applications. It uses **PBKDF2-HMAC-SHA256**, a 16-byte salt and a 32-byte
derived key, with a bounded, self-contained record:

```text
$vault$v1$c14$<base64url salt>$<base64url derived key>
```

It provides synchronous hashing and verification, cooperative verification,
explicit result codes, fixed public buffers and Grasp-owned working storage.
Verification always compares derived keys without a data-dependent early exit.
Its record is a Vault format, not a bcrypt record.

```cpp
#include <Vault.h>

Vault hasher;
if (!hasher.init()) return;
auto record = hasher.hash("demonstration password");
if (!record) return;
auto checked = hasher.compare("demonstration password", record.value);
if (checked && checked.match) {
    // Password verified. Persist record.value when registering a password.
}
```

This quick start uses the native OS random generator. **ESP32 applications
must configure `VaultConfig::randomFill` before generating salts.** A missing
ESP32 callback fails with `EntropyFailed`. This makes the application's entropy
requirements explicit, including when Wi-Fi is disabled. Verification and
hashing with an explicit encoded salt do not need random input.

See the [complete guide](../../docs/vault.md) for ESP32 entropy setup, every
public API family, error handling, cost selection, memory/lifetimes and record
migration. [Runnable examples](../../examples/vault/README.md) cover native
applications and ESP-IDF firmware.

## Build

ESP-IDF component:

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "."
                       PRIV_REQUIRES vault)
```

Vault depends on the local `grasp` component and the SDK's Mbed TLS/PSA Crypto
provider. It does not start a task, change authentication, enable a radio or
change the application's entropy hardware configuration. Project Creator
includes its source in exports; only consumers that declare a dependency link
it into their firmware.

Native CMake:

```cmake
add_subdirectory(path/to/ESPOS/components/vault vault-build)
target_link_libraries(my_app PRIVATE vault::vault)
```

The native build uses Windows CNG (Windows 8 or later) on Windows and OpenSSL 3
on other supported
native hosts. Grasp is reused if already present, or added from the neighboring
component directory. C++20 support propagates to consumers. There is no Arduino
dependency. Core code returns errors and does not require C++ exceptions.

## Testing and provenance

In the ESP-OS source checkout, see `components/vault/tests/README.md` for the
known-answer, differential, parser/failure, lifecycle, concurrency and firmware
suites and their runners. Application exports omit test workspaces.

This is a renamed and adapted derivative of
[ZekStack/knot](https://github.com/ZekStack/knot) **0.3.0**, pinned at
`5cdaf86880ba15c2b2b862287c887674676e68fa`. The original
[MIT license and copyright](LICENSE.md) are preserved.
[UPSTREAM.json](UPSTREAM.json) records the baseline and original source hashes.
The new public header is `Vault.h` (also `vault/Vault.h`), types are in
namespace `vault`, and convenience aliases such as `Vault` and `VaultConfig`
are available globally unless `VAULT_DISABLE_GLOBAL_ALIASES` is defined.

Local changes include Grasp integration, native/ESP-IDF builds, current SDK
crypto APIs, explicit entropy callbacks, strict canonical record parsing,
bounded input handling, always-enabled constant-time verification, examples
and the expanded test suite. Vault generates and accepts `$vault$` records;
old product-name records are not silently accepted.

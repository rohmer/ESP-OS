# Vault password hashing

Vault hashes passwords with PBKDF2-HMAC-SHA256. It stores the cost, random salt
and derived key together so a verifier needs the password and the saved record.
It does not store or recover the original password. Source and license are in
[components/vault](../components/vault/README.md); the
[examples](../examples/vault/README.md) include complete consumer builds.

## Record and cost

```text
$vault$v1$c14$<22-character salt>$<43-character derived key>
```

`v1` specifies PBKDF2-HMAC-SHA256, a 16-byte salt and a 32-byte result.
Salt/key fields use canonical, unpadded base64url (`A-Z`, `a-z`, `0-9`, `-`,
`_`); unused trailing bits must be zero. Costs use canonical decimal without
leading zeroes. Extra fields, whitespace, padding, unknown versions and other
algorithm prefixes are rejected. A full record is at most 80 characters, plus
its null terminator; the public result buffer has additional capacity.

| Cost | PBKDF2 iterations |
| --- | ---: |
| 4 | 1,000 |
| 10 | 64,000 |
| 14 (default) | 1,024,000 |
| 16 (maximum) | 4,096,000 |

The formula is `1000 * 2^(cost - 4)` for costs 4 through 16. `getCost()` and
the compatibility-named `getRounds()` return the **cost**, not the iteration
count. Never interpret a test's reduced cost 4 as a production recommendation.
Measure both verification and hashing time on the real target and choose a
deployment policy appropriate to its workload and offline-guessing threat.

`VaultConfig` defaults to cost 14, accepted cost range 4..16 and a maximum
password length of 72 bytes. The configured range applies to both creation and
verification. Keep historical costs acceptable while upgrading old records;
`needsRehash()` can identify a verified record below the new target cost.
An encoded cost is checked before expensive computation, bounding the work
requested by an untrusted stored record. Applications must also limit login
attempts and concurrency; cost bounds are not a request-rate limiter.

## Configure and initialize

```cpp
#include <Vault.h>
Vault hasher;
VaultConfig config;
config.defaultCost = 14;
config.minCost = 4;       // accepts older records during a controlled upgrade
config.maxCost = 16;
config.maxPasswordLength = 72;
config.memory.allocation = grasp::Placement::Internal;
auto initialized = hasher.init(config);
if (!initialized) {
    // initialized.code and initialized.message describe the failure.
    return;
}
```

The constructor obtains its implementation storage through Grasp. Initialization
validates the configuration and reports failures rather than throwing.
`init()` on an initialized object returns `AlreadyInitialized`. `deinit()` stops
normal use and allows reinitialization; the owner releases retained
implementation/mutex storage when destroyed. Neither `Vault` nor
`VaultCompareOperation` can be copied. Keep initialization, deinitialization and
destruction externally serialized with all users of that object.

`useMutex` defaults to true and serializes normal operations on a Vault instance.
Set it false only when the application supplies serialization. Lifecycle calls
must not race with users even when the mutex is enabled. The compatibility
field `useConstantTimeCompare` must remain true; disabling secure comparison
is rejected during initialization.

## Entropy and salt generation

Native Windows builds use the OS CNG random generator; native OpenSSL builds
use its system-seeded random facility. On ESP32 the application must provide:

```cpp
bool fill_random(std::uint8_t* output, std::size_t size, void* context) noexcept;
config.randomFill = fill_random;
config.randomContext = application_entropy_context;
```

The callback must fill every requested byte with cryptographically suitable
random data and return true, or return false on failure. Its borrowed context
must outlive all salt-generation calls. It must not throw, and it should not
reenter the same Vault object. A callback failure returns `EntropyFailed`, wipes
the temporary salt and never falls back to a weaker source. A callback can also
be supplied on desktop for an application-owned secure entropy service.

The SDK's `esp_fill_random()` alone does not establish that an entropy source
is active. Its security conditions depend on the processor and RF/entropy
configuration. The library therefore does not silently use it, enable ADC
entropy, or assume Wi-Fi is running. See the primary
[ESP32-S3 random-number documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/random.html)
and the matching target's SDK guide.

The isolated firmware example explicitly enables `bootloader_random_enable()`,
generates a salt through its callback, then calls `bootloader_random_disable()`
before RF/ADC and conflicting peripherals are initialized. That sequence belongs
to the application; do not introduce it into another subsystem that already
owns those resources. A hardware-backed, correctly seeded application DRBG is
another possible callback source. Deterministic callbacks in tests are not
production entropy sources, and QEMU cannot establish physical entropy quality.

Salt generation and hashing with automatic salt:

```cpp
auto record = hasher.hash("password supplied by the application");
if (!record) return;
// Store record.value as the credential record; never store the plaintext.
```

Explicit salt generation:

```cpp
auto salt = hasher.genSalt(); // or genSalt(cost)
if (!salt) return;
auto record = hasher.hash("password supplied by the application", salt.value);
if (!record) return;
```

An encoded salt carries its cost. It is intended for controlled APIs/testing
and entropy-owning startup sequences. Generate a fresh random salt for each new
password record; do not reuse a fixed salt from an example.

## Password bytes and caller buffers

Text overloads consume a null-terminated C string. Binary overloads accept
`const uint8_t*` and an explicit byte count, preserving embedded zeroes.
An empty password is supported with a non-null pointer and length zero; null
password pointers are invalid. The library rejects overlong passwords rather
than silently truncating them. A multibyte UTF-8 character counts as multiple
bytes. Vault does not normalize Unicode; the application must apply the same
input policy during registration and login.

```cpp
const std::uint8_t bytes[] = {'a', 0, 'b'};
auto record = hasher.hash(bytes, sizeof(bytes));

char output[VAULT_MAX_HASH_LENGTH + 1];
auto written = hasher.hashTo(bytes, sizeof(bytes), output, sizeof(output));
if (!written) return;
```

`genSaltTo()` and the `hashTo()` overload families write caller-owned buffers.
Pass the actual capacity including space for the terminator. Failed calls leave
a non-null, nonzero-capacity output as an empty C string; no valid partial record
is returned. An exception is rejected input/output overlap: that call returns
`InvalidArgument` with the overlapping buffers untouched, so clearing output
cannot alter the input password or salt. This does not promise that every unused
byte in a caller's old buffer is overwritten. Buffers must be writable, valid
for their stated size and separate from input storage. C-string inputs must be readable through their
terminator or the documented maximum scan length. Use byte-count password
overloads when the application already knows a buffer's length.

The library's fixed return buffers are `VaultSaltResult::value` and
`VaultHashResult::value`. They contain credential records, not plaintext.
Vault clears its owned password/HMAC work state when an operation completes,
fails, is cancelled or is destroyed. Caller-owned input and provider-owned
internal state remain subject to their respective ownership contracts.

## Verify and upgrade

```cpp
auto checked = hasher.compare(candidate_password, stored_record);
if (!checked) {
    // Invalid record, configuration, allocation or cryptographic failure.
    return;
}
if (!checked.match) {
    // Normal wrong-password result. The operation itself succeeded.
    return;
}
// Authenticate only after both checks above.
if (hasher.needsRehash(stored_record)) {
    auto replacement = hasher.hash(candidate_password);
    if (replacement) {
        // Persist atomically after successful verification; handle storage errors.
    }
}
```

A result's boolean conversion means `code == VaultCode::Ok`; it does not mean
the password matched. Wrong passwords yield an OK comparison with `match ==
false`. Errors never produce a matching result. Verification compares all
32 derived-key bytes without an early return on the first mismatch. Functional
tests exercise mismatch positions; they are not a proof of constant execution
time on every compiler, processor or calling application.

`needsRehash(record, targetCost)` checks whether the record should be upgraded.
Malformed records or invalid targets yield true; this helper never authenticates
a user. `getInfo()` returns record metadata (`algorithm == "vault"`,
`version == "v1"` and cost); v1 identifies the PBKDF2 construction described
above.
`getCost()`/`getRounds()` return the encoded cost. Always verify before replacing
a credential record.

## Cooperative verification

```cpp
VaultCompareOperation operation;
auto begun = hasher.beginCompare(operation, candidate_password, stored_record);
if (!begun) return;
auto step = operation.step(128);
while (step.inProgress()) {
    // Return to an event loop, or vTaskDelay(1) under FreeRTOS.
    step = operation.step(128);
}
if (step.completed() && step.match) {
    // Verified.
}
```

The budget counts PBKDF2 HMAC iterations, not milliseconds. Time one slice on
the actual target and choose a budget compatible with the application. A zero
budget is invalid. Progress reports `iterationsCompleted` and `iterationsTotal`.
The operation owns copied input/crypto state; a begun operation can finish
after its Vault instance is deinitialized or destroyed.

`cancel()` releases sensitive active crypto state. An operation can be reused
with another successful `beginCompare()` after completion or cancellation;
beginning again while active is rejected. It is a single-owner state machine:
never call step, cancel, restart, diagnostics or destruction concurrently on
the same operation. Another task should signal the owner to cancel between
steps rather than manipulating the operation directly. Inspect terminal status
and result codes; Idle, Cancelled and Failed are not authenticated states.

Synchronous `hash()`/`hashTo()` and `compare()` can be expensive. Run them in an
appropriate application/background task, keep the SDK idle/watchdog policy
working, and avoid high-priority cron dispatch or UI event callbacks. Cooperative
verification bounds work per step but does not create or schedule a worker.

## Memory, backend and errors

Grasp owns Vault implementation, operation and wrapper storage. The Vault
implementation and mutex control storage stay internal. Cooperative operation
and HMAC wrapper state default to internal RAM; `memory.allocation` permits an
explicit alternate placement for that state, but
putting secrets in external RAM is an application decision. The memory policy's
task-stack member is retained for API consistency; Vault itself creates no task.
See the [Grasp guide](memory-management.md).

On ESP32, mutexes use the FreeRTOS recursive-mutex API. Native builds
use an OS recursive mutex. `getDiagnostics()` and operation diagnostics report
the placement/region of Vault-owned wrappers. The crypto provider can allocate
its own key slots or internal buffers under its own SDK/OS allocation policy;
those are not all relocated by `config.memory.allocation`. Provider objects
are released through their matching provider APIs.

Common codes include `NotInitialized`, `AlreadyInitialized`, `InvalidArgument`,
`InvalidCost`, `InvalidSalt`, `InvalidHash`, `PasswordTooLong`, `EntropyFailed`,
`AllocationFailed`, `BufferTooSmall`, `UnsupportedVersion`,
`UnsupportedAlgorithm`, `HashFailed` and `CryptoError`. `codeToString()` returns
a diagnostic name; `cryptoBackendName()` identifies the selected provider.
Applications should deny authentication on errors while keeping operational
failure handling separate from an ordinary wrong-password result. Avoid logging
plaintext passwords or callback entropy.

## Upstream records and validation

Vault deliberately generates/accepts `$vault$v1$` records. Knot's old
`$knot$v1$` prefix is rejected. The PBKDF2 construction and cost mapping remain
the same; a controlled migration can convert a **canonical** old v1 prefix,
verify with Vault using the candidate password, then generate and atomically
save a fresh Vault record. Never treat a prefix rewrite as authentication or
persist a replacement before verification. Old noncanonical records need a
separate, tested migration policy.

The source checkout's `components/vault/tests/README.md` documents independent
vectors, differential tests, parser/adversarial tests, fault injection,
cooperative lifecycle tests and ESP-IDF execution. No finite test suite is a
cryptographic audit or proves every side channel. The validation record
distinguishes native, emulator, compile-only and physical-hardware coverage.

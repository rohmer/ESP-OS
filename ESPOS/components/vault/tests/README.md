# Vault testing suite

This suite checks password-hashing results, encoding, input validation,
cooperative verification, failures, ownership, concurrency and the package.
The [validation record](VALIDATION.md) lists completed runs. Run it from the
complete ESP-OS source checkout: allocation-failure tests reuse Grasp's heap
and FreeRTOS models. Project Creator exports omit test workspaces.

## Native tests

On Windows, from the workspace root:

```powershell
./ESPOS/components/vault/tests/run_native.ps1
```

Install Visual Studio's C++ desktop tools, CMake, Ninja and Python first. The
wrapper imports an x64 compiler environment into its own process. It accepts
`-VcVersion 14.44` to select that installed compiler, `-Jobs`, `-Repeat`, and
explicit `-CMake`, `-CTest`, `-Python` and `-BuildDirectory` paths.

From Linux/macOS, or an already activated development terminal:

```sh
python ESPOS/components/vault/tests/run_native.py
```

Windows uses the production Windows CNG backend. Linux/macOS use the
production OpenSSL 3 backend and require its development package. The runner
does not download dependencies. It builds Release C++20 with assertions active,
compiles the production Vault implementation without exception support and
runs CTest. Failures propagate through a nonzero exit code. Logs, executables
and `results.xml` (JUnit) go under `ESPOS/build/vault-native`.

For AddressSanitizer and UndefinedBehaviorSanitizer with GCC/Clang:

```sh
python ESPOS/components/vault/tests/run_native.py --build-dir ESPOS/build/vault-sanitized --sanitizers
```

Use a new build directory when changing compiler, generator or instrumentation.
The sanitizer option rejects unsupported MSVC builds. To repeat every test ten
times or rerun a smaller area after building:

```sh
python ESPOS/components/vault/tests/run_native.py --repeat 10
ctest --test-dir ESPOS/build/vault-native -R "parser|buffer|fault" --output-on-failure
```

## Coverage matrix

| Test | Coverage |
| --- | --- |
| `vault_contract` | Initialization, lifecycle, result codes, correct/wrong passwords, empty/binary/UTF-8 input, every password length 0–73, every configured limit 1–72 with exact-size unterminated input, all 256 default-cost and placement values, RNG callbacks/context, failed entropy, constant-time-policy enforcement and rehash metadata |
| `vault_buffer` | Every output capacity 0–99, exact buffers, untouched surrounding canaries, null/zero capacities, error-output clearing, all six public `hashTo` overloads with overlapping inputs/output, partial aliases and adjacent valid buffers |
| `vault_parser` | All numeric costs 0–255, leading zeros, unsupported algorithms/versions, exact field lengths, canonical base64url trailing bits, truncation, every byte substitution at every position of a cost-4 record, 20,000 fixed-seed malformed inputs and cleared parser output after rejection |
| `vault_cooperative` | Budgets 1, 2, 3, 17, 999, 1000, 1001 and UINT32_MAX; monotonic/bounded progress, wrong passwords, terminal state, active-restart rejection, cancellation at several positions, zero-budget failure, reuse and independence after owner deinitialization/destruction |
| `vault_thread` | Eight host threads sharing one normally locked Vault instance: 1,600 synchronous comparisons and 800 independently owned cooperative operations |
| `vault_python_differential` | 232 independent PBKDF2/HMAC results, binary and empty keys, SHA-256 block-boundary password lengths, randomized input, RFC HMAC vectors and maximum 4,096,000-iteration derivation |
| `vault_fault` | Fail each of four backing allocation stages, recursive-mutex creation failure, RNG/KDF/HMAC creation/digest failures, 1,000 complete/cancel/destroy lifecycles, live-allocation maps and observation that copied password bytes are wiped before release |
| `vault_namespace` | Public `vault/Vault.h` include and namespace-only API with global aliases disabled |
| `vault_upstream_*` | Adapted upstream internal, cooperative and memory contracts; expectations updated for Vault's strict format and mandatory comparison policy |
| `vault_package_contract` | Pinned source revision, original MIT license/hash, production naming and working local documentation links |

The differential test uses Python's `hashlib`/`hmac` as an independent
reference. It includes HMAC-SHA256 cases 1–3 from
[RFC 4231](https://www.rfc-editor.org/rfc/rfc4231.html). The fixed firmware
records in `fixtures/PasswordVectors.h` were generated separately with Python
PBKDF2-HMAC-SHA256, following the
[PBKDF2 definition](https://www.rfc-editor.org/rfc/rfc8018.html#section-5.2).
Native production-provider tests and fake-backend policy tests are separate
executables; the fake backend deliberately does not implement cryptography.

## ESP32 firmware

The [firmware guide](firmware/README.md) describes real ESP-IDF/PSA tests and
the bounded QEMU runner:

```powershell
python ESPOS/components/vault/tests/run_firmware.py
python ESPOS/components/vault/tests/run_firmware.py --target esp32p4 --build-only
```

The ESP-IDF 6.1 fixture checks six independent stored records, including empty,
embedded-NUL, UTF-8 and 72-byte passwords; synchronous/cooperative agreement;
100 real PSA key/context creation-and-cancellation cycles; heap integrity; and
two actual FreeRTOS tasks performing concurrent verification. It also checks
that salt generation fails when an ESP entropy callback is absent.

The test callback is **deterministic and test-only**. It makes known-answer
records repeatable and provides no production entropy guarantee. The fixture
uses cost 4 to bound test runtime; the library's default remains cost 14.

## Scope of the evidence

No finite suite proves every workload or cryptographic property. Bytewise
mismatch tests check functional comparison behavior, not a formal timing or
side-channel proof. Heap observations cover Grasp-owned copied state; provider
internals retain their OS/PSA ownership contracts. The 100-cycle firmware heap
guard allows up to 512 bytes of one-time provider caching and detects larger
retained growth; native fault tests require exact empty allocation maps.

QEMU executes actual SDK allocator, FreeRTOS and PSA code. It does not validate
physical hardware entropy quality, electrical behavior, cache-off execution,
power-analysis resistance or the security of an application's password policy,
rate limiting, transport and storage. P4 compilation is recorded separately
from executed S3 firmware. This package has not undergone an independent
cryptographic audit.

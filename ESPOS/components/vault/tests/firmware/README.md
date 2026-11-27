# ESP-IDF Vault contracts

This isolated application uses the production Vault PSA backend supplied by
ESP-IDF 6.1's Mbed TLS 4 provider. It links the local Vault and Grasp components;
Arduino and OpenSSL are not required.

Activate the ESP-IDF environment and, from the workspace root, run:

```powershell
python ESPOS/components/vault/tests/run_firmware.py
python ESPOS/components/vault/tests/run_firmware.py --target esp32p4 --build-only
```

The runner builds into `ESPOS/build/vault-qa-esp32s3` or
`ESPOS/build/vault-qa-esp32p4`, with separate SDK configurations. Use
`--build-dir <path>` for another output directory. S3 execution requires the
bundled Windows QEMU installation at
`ESPOS/tools/qemu/windows-x64/qemu`. The runner waits at most 45 seconds by
default (`--timeout` changes this), saves `qemu.log`, requires the completion
marker and stops only its own emulator child. It never flashes a board.

Ordinary SDK build/flash commands also work from this fixture directory after
selecting the correct target and configuring the board:

```sh
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

Only the explicit SDK `flash` command above writes physical hardware. The
QEMU runner defaults do not configure a particular physical display board.

Successful execution prints:

```text
VAULT_LIFECYCLE_OK cycles=100 free_before=... free_after=...
VAULT_CONCURRENCY_OK tasks=2 sync=16 cooperative=16
VAULT_CRYPTO_OK backend=mbedtls-psa vectors=6 cycles=100
VAULT_FIRMWARE_DONE checks=... duration_us=...
```

The checks cover six Python-derived records, including empty and embedded-NUL
passwords, synchronous and cooperative matches, wrong passwords, cancellation,
Grasp internal placement, callback-driven salt generation, missing-callback
failure, byte/output boundaries, repeated PSA cleanup and heap integrity. Two
FreeRTOS tasks each own a Vault instance and perform eight synchronous plus
eight cooperative checks. Their C++ owners are destroyed before reporting
completion; task deletion does not unwind a task's C++ stack.

The deterministic `fixtureRandom` callback is explicitly for tests. It must
never be used as a production salt generator. See the main Vault documentation
for the application's entropy-provider contract. QEMU timing is a test-run
duration, not a board password-hashing benchmark or a hardware entropy test.

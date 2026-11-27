# LwM2M tests

The suite builds the real facade, transport, Grasp integration and bundled
Wakaama sources. The [API guide](../../../docs/lwm2m.md) defines the supported
profile, and the [security guide](../../../docs/lwm2m-security.md) documents DTLS
and bootstrap. See [recorded results](VALIDATION.md).

## Native

With a C/C++20 toolchain, CMake, Ninja and Python:

```powershell
./ESPOS/components/lwm2m/tests/run_native.ps1 -VcVersion 14.44 -Jobs 2
```

```sh
python3 ESPOS/components/lwm2m/tests/run_native.py --jobs 2
python3 ESPOS/components/lwm2m/tests/run_native.py \
  --build-dir ESPOS/build/lwm2m-linux-asan --sanitizers --jobs 2
```

The runners accept explicit tool and build paths. They perform no downloads.
Production C++ compiles with exceptions disabled; Release assertions remain
enabled. CTest XML and `Testing/Temporary/LastTest.log` identify exact outcomes.
Use separate build directories for different toolchains.

Coverage includes typed resources and TLV, invalid configuration and malformed
input, memory/block budgets, allocation ownership, lifecycle cycles, actual
IPv4/IPv6 UDP, source matching, deadlines, truncation and zero-length datagrams.
Focused failure tests cover each configure allocation stage, incomplete URI
parsing without application callbacks, pending-registration cleanup, block
buffer failure/retry, and TLV hierarchy/depth/truncation/ownership rollback.
DTLS tests use an actual cookie-enabled PSK peer for IPv4/IPv6, binary identities,
16/32/64-byte keys, wrong credentials, tampered/replayed records, atomic truncation,
peer binding and repeated cleanup. Bootstrap tests cover staging/rollback,
durable Finish commit exactly once, duplicate ACK replay, secure handoff,
factory-account protection, wrong-server/downgrade rejection and stored restore.
Provisioning tests cover version/CRC/length validation, native atomic-file storage
and injected NVS preparation/publication failure paths.
The package contract verifies all 148 Wakaama and 2,050 native TLS source hashes, notices, entry
points and local documentation links. The native example is built as part of
the suite.

The [wire peer](wire_interop_test.py) uses independent Python byte encoding and
standard-library sockets. It launches only its own native client and binds
IPv4 loopback. It checks registration parameters, mandatory object access,
five read/write types, TLV instance reads, discovery, validation, execute,
duplicate execute without repeated side effects,
Observe, rejection of an unconfigured UDP peer, registration updates and
acknowledged deregistration.

Optional independent-server testing uses a locally supplied Eclipse Leshan
demo JAR and Java runtime. These are test dependencies, not firmware components;
the test starts and stops its own server on loopback and uses no system service.

Configure these cache paths in a native test build to enable it, then run
`ctest --test-dir <build> --output-on-failure`:

```sh
cmake -S ESPOS/components/lwm2m/tests/native -B ESPOS/build/lwm2m-leshan -G Ninja \
  -DLWM2M_TEST_JAVA=/path/to/java \
  -DLWM2M_TEST_LESHAN_JAR=/path/to/leshan-demo-server-2.0.0-M18-jar-with-dependencies.jar \
  -DLWM2M_TEST_BOOTSTRAP_JAR=/path/to/leshan-demo-bsserver-2.0.0-M18-jar-with-dependencies.jar
cmake --build ESPOS/build/lwm2m-leshan
```

The [Leshan test](leshan_interop_test.py) supplies the
[demonstration object model](models/10250.xml) and checks registration, device
read, TLV read/write, execute, discovery, Observe setup/cancellation, Security
object denial and acknowledged deregistration. Its HTTP transcript and child
logs are saved under the test build. Use a compatible Java runtime; recorded
validation identifies the exact version tested.

Supplying the bootstrap JAR also enables
[secure interoperability](secure_leshan_interop_test.py): actual DTLS registration,
TLV write/execute/readback, wrong keys and identities, plaintext injection,
Bootstrap Delete/Write/Finish with a different management PSK, and durable restore
after the bootstrap server has stopped. A corrupted profile must fail closed.
All listeners use loopback; test credentials remain in owned test files and are
omitted from HTTP transcripts/client logs.

## SDK and emulator

From an initialized SDK environment, with bundled ESP-OS QEMU installed:

```sh
python ESPOS/components/lwm2m/tests/run_firmware.py --target esp32s3
python ESPOS/components/lwm2m/tests/run_firmware.py --target esp32p4 --build-only
```

The [fixture](firmware/main/main.cpp) runs actual FreeRTOS and Grasp with an
independent literal CoAP peer and fixed packet storage. It initializes no
physical network, checks read/write/execute and registration lifecycle, repeats
ownership cycles and compares the internal heap. It also runs an actual SDK
Mbed TLS cookie-enabled PSK server with 16/64-byte keys over fixed in-memory
UDP queues, checks encrypted registration and resource operations, wrong-PSK
failures without plaintext, and real NVS commit/reopen/restore. A functional
fault shim invokes the selected production TLS master-secret routine with
injected transcript-hash errors and checks failure propagation/output integrity.
Its finite runner stops only
the QEMU child it created, including failure paths.

Host malformed-input trials and emulator checks are not LwM2M certification.
Physical networking, external PSRAM, deployment timing and secure transports
require separate validation.

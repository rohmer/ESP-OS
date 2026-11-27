# Native DTLS, bootstrap and restore example

The standalone example uses the [LwM2M security API](../../../docs/lwm2m-security.md),
an external LwM2M server and the shared counter model. Native TLS sources are
included; no dependency is downloaded while configuring the build.

```sh
cmake -S ESPOS/examples/lwm2m/secure_native -B ESPOS/build/lwm2m-secure-example -G Ninja
cmake --build ESPOS/build/lwm2m-secure-example
```

Windows adds `.exe` to the executable name. Use a configured C++20 toolchain.

## Credential input

Create a protected file **outside the source tree** containing exactly two lines:

```text
identity_hex=6573706f732d6465766963652d3031
key_hex=000102030405060708090a0b0c0d0e0f
```

These are public test values: identity `espos-device-01` and a 16-byte test key.
Use them only with an isolated test server. A deployment must obtain a unique
securely generated key through its provisioning process. The library supports
binary identities; the file encodes both identity and key as hex. Identity length
is 1–128 bytes; key length is 16–64 bytes. The program never logs either value
and takes a filename rather than credentials on its command line.

## Preprovisioned account

Configure the same endpoint, identity and key at the management server, then run:

```sh
ESPOS/build/lwm2m-secure-example/lwm2m_secure_example psk 127.0.0.1 5684 espos-device-01 /protected/management-credentials.txt 30
```

The program authenticates DTLS, registers, services the counter resources for
30 seconds after acknowledgement, deregisters and waits for acknowledgement.
Success prints `LWM2M_SECURE_EXAMPLE_OK`. A wrong identity/key fails without a
plaintext connection. DNS names and explicit IPv4/IPv6 addresses are supported.

## Bootstrap and restart

Supply a **bootstrap** identity/key in a separate factory credential file.
Configure the bootstrap server to provision a different management account:
Security instance 1, Server instance 0, matching nonzero short ID, lifetime at
least 30 seconds, binding `U`, minimum period 0, and disabled-notification storage
false. The factory bootstrap account uses Security instance 0.

```sh
ESPOS/build/lwm2m-secure-example/lwm2m_secure_example bootstrap 127.0.0.1 5784 espos-device-01 /protected/factory-credentials.txt /protected/management-profile.bin 30
```

The parent directory for the saved record must already exist. The program stages
bootstrap writes, commits the validated management record before acknowledging
Finish, and authenticates a new management connection. The saved file contains
credentials and requires protected filesystem storage; its CRC is not encryption.

Restart with only the management record:

```sh
ESPOS/build/lwm2m-secure-example/lwm2m_secure_example resume espos-device-01 /protected/management-profile.bin 30
```

Resume loads and authenticates the saved account. It does not need the bootstrap
server, and it does not fall back to bootstrap or NoSec on missing/corrupt data
or authentication failure. For initial bootstrap after a missing record, an
application must make that decision explicitly. Keep factory credentials
separately for later authorized rebootstrap.

The example configures 32 duplicate-cache entries and a 128 KiB client budget.
TLS/provider/socket memory is additional. Resource callbacks use fixed storage,
set notification flags, and flush notifications after polling.

## Independent server test

The [secure Leshan runner](../../../components/lwm2m/tests/secure_leshan_interop_test.py)
starts isolated management and bootstrap servers on loopback, installs test
accounts through their APIs, runs all three modes, stops the bootstrap server
before restore, and checks wrong credentials and corrupted storage. It supplies
the demonstration object model and stops only its own processes. Java/server
JAR paths are explicit; no public server is contacted. See the
[test instructions](../../../components/lwm2m/tests/README.md).

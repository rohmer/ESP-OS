# LwM2M DTLS and bootstrap provisioning

The [LwM2M client](lwm2m.md) supports **DTLS 1.2 PSK**, using
`TLS_PSK_WITH_AES_128_CCM_8`, and client-initiated bootstrap provisioning of one
management server. Bootstrap and management use separate authenticated sessions
and can use different identities/keys. There is no automatic plaintext fallback.

## Preprovisioned PSK connection

Obtain a device identity and key from application-owned factory provisioning or
protected storage. `identity` and `key` below are binary byte spans containing
those values, not hexadecimal text:

```cpp
#include <Lwm2m.h>
#include <lwm2m/DtlsTransport.h>
#include <lwm2m/UdpTransport.h>

lwm2m::UdpTransport raw; // Outlives DTLS and Client.
auto result = raw.open();
if (!result) return;
lwm2m::Endpoint server;
result = raw.resolve("192.0.2.10", 5684, server);
if (!result) return;
lwm2m::DtlsTransport secure;
result = secure.configure(raw);
if (!result) return;

lwm2m::Config config;
config.endpointName = "espos-device-01";
config.serverUri = "coaps://192.0.2.10:5684";
config.security = {lwm2m::SecurityMode::PreSharedKey, identity, key};
lwm2m::Client client;
result = client.configure(secure, server, config, resources);
if (!result) return; // Handshake/authentication must succeed.
// Repeatedly service client.poll(...), then inspect client.registered().
```

`resources` is the application resource array described in the API guide; omit
it to expose only built-in objects. A PSK identity is **1 through 128 bytes**;
the key is **16 through 64 bytes**. Identities may contain NUL and arbitrary
binary bytes at the library API. The server must hold exactly the matching
identity and key. Native and ESP-IDF tests include 16- and 64-byte keys.

`configure()` copies credentials and completes a bounded handshake before
returning success. It verifies the transport's authenticated peer/credential
binding, rather than trusting `isSecure()` alone. The first `poll()` starts
CoAP registration. An authenticated connection is distinct from a registration
acknowledgement. DNS/DTLS session setup occurs outside the global Wakaama gate.

PSK authenticates possession of the shared key. It does not validate an X.509
hostname or CA chain. The application resolves the intended server and supplies
its endpoint; the adapter filters every incoming UDP packet by that endpoint.
Use a unique, securely generated device key in deployments, rather than the
public deterministic keys used by tests.

## DTLS transport contract

`DtlsTransport::configure(raw, options)` borrows a raw datagram transport. It
owns Grasp-backed control/scratch buffers and credential copies. The TLS provider
uses its own supported allocation/release API. One actor serializes each DTLS
adapter; it creates no task and does not close the borrowed raw socket.

`openSession(peer, security, timeoutMs)` performs authentication. An exact
authenticated peer/identity/key match can be reused; changed credentials require
a new session. `authenticatedFor()` checks that binding. `closeSession()` drops
and clears crypto/session state. `reset()` also frees the adapter's owned state.
The client manages these operations during configure, restore and bootstrap
handoff. Use the adapter methods directly only when the application owns the
session lifecycle.

| DTLS option | Default |
| --- | --- |
| Maximum plaintext application datagram | 2,048 bytes |
| Maximum raw UDP datagram | 4,096 bytes |
| MTU | 2,304 bytes |
| Minimum/maximum handshake retransmission delay | 250 / 2,000 ms |
| Bad-MAC limit | 32 |
| Scratch placement | `PreferExternal` |

The default MTU accommodates a 2,048-byte LwM2M datagram. Smaller MTUs can reduce
`maxPayloadBytes()`; an oversized write returns `MessageTooLarge` without
transmitting a partial application message. A truncated receive discards the
entire remaining application datagram and reports an error, preserving the next
datagram. Authentication, record integrity and replay handling belong to the TLS
provider; unauthenticated plaintext is never delivered to LwM2M.

`Config::handshakeTimeoutMs` defaults to 10,000 ms. Silent or incorrect peers can
produce a timeout; TLS alerts and authentication/binding errors fail the
operation. Neither condition retries using NoSec. `lastTlsError()` exposes a
provider diagnostic code without including key material.
During bootstrap handoff, a `poll()` may also resolve the provisioned URI and
perform a handshake outside the vendor gate. The handshake uses its own configured
deadline; name resolution follows the transport's resolver policy. The poll receive
timeout is not a bound on this entire handoff. Service the client from an actor
that can accommodate those operations.

## Bootstrap startup and secure handoff

The application provides the bootstrap server's URI, resolved endpoint, identity
and PSK as a factory root. Keep that factory account separate from the mutable
management record. A typical startup sequence is:

1. Open application storage and configure the DTLS adapter.
2. Call `client.restore(secure, baseConfig, store, resources)`.
3. If and only if the result is `NotReady` because storage is empty, call
   `configureBootstrap()` with the factory bootstrap account.
4. Poll through `State::Bootstrapping` until management registration succeeds.
5. On corruption, authentication failure or another error, stop and handle it;
   do not reinterpret the failure as an empty store.

```cpp
// store is a caller-owned ProvisioningStore that outlives the client.
lwm2m::Config base;
base.endpointName = "espos-device-01";
auto result = client.restore(secure, base, store, resources);
if (result.status == lwm2m::Status::NotReady) {
    lwm2m::Config factory = base;
    factory.serverUri = "coaps://192.0.2.20:5684";
    factory.security = {lwm2m::SecurityMode::PreSharedKey, bootstrapIdentity, bootstrapKey};
    factory.securityInstanceId = 0;
    result = client.configureBootstrap(secure, bootstrapEndpoint, factory, store, resources);
}
if (!result) return;
// Poll regularly; no network or provisioning task is created automatically.
```

`configureBootstrap()` authenticates the pinned bootstrap endpoint. The client
sends `POST /bs?ep=...`, accepts authorized Bootstrap Delete/Write operations
into a **staged** Security/Server account, and validates consistency when the
server sends `POST /bs` (Bootstrap Finish). A successful Finish requires an atomic
store commit before the 2.04 acknowledgement. The client then retains the
bootstrap session for an ACK replay grace period and authenticates a new session
to the management server using the provisioned credentials.

The factory bootstrap account cannot be overwritten or deleted through this
interface. A PSK bootstrap root cannot provision a NoSec management account,
even if `allowInsecure` was set. The factory credential copies held by the
client are cleared on handoff; the application must retain the factory root
separately for any later explicit rebootstrap. Only the management account is
stored in `ProvisioningStore`.
An explicitly selected NoSec bootstrap transport also requires
`allowInsecure=true`; it supplies no authentication and is reserved for isolated
legacy/test use. The secure examples never select it.

Rejected or malformed writes leave the prior staged field set intact; valid
partial updates change the staging account. Missing
credentials, inconsistent short IDs, unsupported security/binding settings and
store failures prevent successful Finish. The prior committed profile remains
available after ordinary pre-publication failures. An indeterminate storage
outcome is reported as an error and requires explicit recovery.

Duplicate requests do not repeat application operations or store commits.
Finish ACKs can be replayed during `bootstrapHandoffDelayMs` (default 2,500 ms,
maximum 10,000). This is a bounded replay window, not an unlimited guarantee
after the bootstrap session closes. Sending the initial Finish acknowledgement
must succeed before handoff. `bootstrapTimeoutMs` defaults to 60,000 ms.

Application resource callbacks are not invoked while processing bootstrap
configuration. Device and statically configured application objects survive
handoff. Management requests cannot read the Security object, including the
provisioned secret key. Call `reset()` before explicitly starting a new bootstrap
procedure; restore does not initiate bootstrap automatically.

## Supported provisioning fields

This profile accepts one management Security instance and one Server instance.
It validates complete object/instance TLV writes and supported single-resource
writes. Object IDs 0/1 are private provisioning data; the factory Security
instance is retained when Bootstrap Delete targets `/`.

| Object | Fields |
| --- | --- |
| Security 0 | URI, Bootstrap=false, PSK security mode, identity, empty server-public-key field, secret key, short server ID; bounded nonnegative holdoff/timeout values |
| Server 1 | Matching short ID, lifetime, UDP binding `U`; this profile uses zero default timing attributes and does not store disabled notifications |

Use Security instance 1 and Server instance 0 when the factory root is Security
instance 0. The instance IDs can differ; both are persisted and restored. Server
short IDs 0 and 65535 are rejected. SMS, certificates/RPK, account replacement,
multiple management servers, Access Control provisioning and arbitrary dynamic
application objects are outside this profile. Nonempty unsupported fields are
rejected rather than silently changing the security policy.

Bootstrap packets must fit `maxPacketBytes` (at most 2,048 bytes). Bootstrap
Block1/Block2 are explicitly rejected; the documented single-account TLV record
fits in one packet. The immutable factory root and static application model are
deliberate constraints, not full support for every bootstrap operation.

For the Leshan demo, set `defaultMinPeriod: 0`, `notifIfDisabled: false`, and
binding `U`. Omit unsupported optional fields. The test supplies nullable SMS
fields as `null` to prevent the server from serializing SMS resources.

## Persistent stores

`ProvisionedServer` owns bounded URI, identity and key arrays plus security/server
instance IDs, short ID and lifetime. Its destructor and `clear()` wipe its
credential storage. The codec uses a versioned little-endian 32-byte header,
bounded payload and CRC32, with a maximum record of 512 bytes. Decode requires
the exact record length, validates its contents and clears output on failure.
CRC detects accidental corruption; it does not provide authentication,
encryption or rollback protection.

- **`FileProvisioningStore`** uses an application-selected path, an exclusive
  same-directory temporary file, file flush and atomic replacement. POSIX also
  flushes the parent directory. It does not create missing parent directories.
- **`NvsProvisioningStore`** uses two blobs and a selector in an application-owned
  NVS namespace. The inactive slot is prepared before the selector is published.
  The application initializes the NVS partition before `open()`; the adapter
  never erases NVS or creates encryption keys.
- A custom **`ProvisioningStore`** must distinguish missing data (`NotReady`)
  from corruption and implement `load()` and atomic `commit()`.

One actor owns each store/path. A failure after publication or during a final
durability flush may leave either complete version durable; the adapter reports
that uncertainty rather than promising an impossible rollback. Bootstrap
withholds success and requires explicit recovery after such an error.

Stored records contain credentials. Use protected host filesystem storage and
configure the device's NVS/flash encryption and access policy for deployment.
The adapters **do not enable or enforce at-rest encryption**. Keep real credential
files and persistent records outside source/export trees. No key material is
included in client logs or command-line values. Wrapper credential copies and
temporary Wakaama allocation bodies are cleared when released; provider-owned
memory retains its provider's lifetime contract.

## Provider configuration and provenance

Native builds compile a minimal PSK/CCM profile from included **Mbed TLS 3.6.8**
sources. [TLS_UPSTREAM.json](../components/lwm2m/TLS_UPSTREAM.json) records the
official archive hash and all 2,050 original files. The selected license is
Apache-2.0; original license notices remain included. ESP-IDF uses its bundled
Mbed TLS provider, including PSA opaque PSKs for 16–64-byte keys when using
Mbed TLS 4.x (tested with ESP-IDF 6.1 and Mbed TLS 4.1.0).

ESP-OS selects these defaults when `libraries.lwm2m` is enabled:

```text
CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y
CONFIG_MBEDTLS_SSL_PROTO_DTLS=y
CONFIG_MBEDTLS_PSK_MODES=y
CONFIG_MBEDTLS_KEY_EXCHANGE_PSK=y
CONFIG_MBEDTLS_CCM_C=y
```

Standalone examples/fixtures include the same settings. For an existing SDK
configuration, apply them through menuconfig or regenerate the project; SDK
defaults alone do not overwrite saved choices. Missing provider features return
`Unsupported`, never a plaintext connection.

ESP-IDF 6.1's Mbed TLS 4.1.0 needs the Extended Master Secret error-propagation
fix described in the [upstream CVE-2026-50581 advisory](https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2026-07-extended-master-secret-calculation-failure-ignored/).
The integration applies an exact, guarded build-local copy of that fix when
needed and records input/output hashes. It leaves the installed SDK unchanged
and skips an already fixed provider. This is a targeted backport for the
supported PSK path, not an upgrade of all SDK cryptographic components.

## Examples and validation

- [Native PSK/bootstrap/restore example](../examples/lwm2m/secure_native/README.md)
- [ESP-IDF DTLS and NVS bootstrap example](../examples/lwm2m/secure_esp_idf/README.md)
- [Test commands](../components/lwm2m/tests/README.md)
- [Recorded validation](../components/lwm2m/tests/VALIDATION.md)

Tests include actual independent Leshan DTLS and bootstrap servers, wrong
credentials, tampered/replayed records, plaintext injection, durable restart
with the bootstrap server stopped, and storage failure/corruption. Emulator
tests use actual SDK DTLS plus real NVS. No physical board or external server
is required by the isolated test runners.

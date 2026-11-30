# OTA manager

`ota_manager` wraps ESP-IDF `esp_https_ota` and `esp_ota_ops` in an optional
C++20 service. Include `<espos/OtaManager.h>` and depend on `ota_manager`.
`begin` starts an idle service; it never checks a server, downloads, reboots,
marks an image healthy or modifies partition tables. `request` is an explicit
application action. Neither polling nor an idle URL triggers an update.

Requests require HTTPS, a verified caller-provided PEM CA or enabled ESP-IDF
certificate bundle, and two OTA app slots (`ota_0`, `ota_1`) plus an `otadata`
partition of at least 8192 bytes. The candidate partition must differ from the
running partition. Hostnames remain verified; URL credentials and control
characters are rejected and automatic redirects are disabled. Do not enable
insecure TLS globally to work around a certificate failure.

`Config::requireSigned` defaults to true. Idle startup is allowed without a
configured signer, but `request` fails `SecurityPolicy` before any network call
unless both `CONFIG_SECURE_SIGNED_ON_UPDATE` and `CONFIG_SECURE_SIGNED_ON_BOOT`
are active. Configure the native ESP-IDF signing scheme and trusted verification
key as a separate provisioning/build policy. This component does not invent a
signature sidecar protocol, sign binaries, burn eFuses or provision keys. Setting
`requireSigned=false` is an explicit development policy; HTTPS verification
still applies. TLS transport authentication does not replace image signatures.

The worker streams each SDK chunk directly into the inactive flash partition.
It checks the application descriptor's project name, rejects the running version
unless explicitly allowed, and optionally requires an exact `expectedVersion`.
Version strings are opaque: no semantic-version ordering is assumed. ESP-IDF
validates image/chip/revision/bounds, image integrity, the configured signature
and any separately enabled native anti-rollback policy. `ReadyToReboot` means
`esp_https_ota_finish` succeeded and selected the image for next boot. The
application chooses when to reboot; there is no implicit reboot in this library.

Status includes state, bytes received, total bytes when known, result, native
error and pending rollback validation. SDK I/O occurs in a permanent static
8192-byte-stack worker; application-owned URL/version buffers are bounded.
SDK transport/OTA handles retain SDK ownership and are released by SDK abort or
finish. Certificate storage and injected backend contexts must remain alive
until `stop` succeeds. On `Timeout`, cancellation remains requested and all
in-flight state is retained; retry `stop` later. Never free backend context or
certificate storage after a timed-out stop. `cancel` is cooperative between SDK
calls; an already-entered final commit cannot be undone. No worker is forcibly
deleted. The static worker parks after stop and is reused on restart.

Enable `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` for pending-verification behavior.
After a new image boots, application startup must run its real health criteria
and then call `markApplicationHealthy`. That is the only service path to
`esp_ota_mark_app_valid_cancel_rollback`; the OTA worker never marks health.
Requests are rejected while the running image is pending verification. Preserve
the SDK's rollback boot behavior on failed health; do not mark valid merely
because a timer elapsed. Native anti-rollback provisioning and its eFuse policy
remain an application/device security responsibility.

See `examples/ota_manager/Update.cpp`. Host builds use `poll` to advance an
injected streaming backend and never access hardware:

```sh
cmake -S tests/ota_manager -B build/ota-manager
cmake --build build/ota-manager
ctest --test-dir build/ota-manager --output-on-failure
```

Tests cover unsigned-policy refusal before network use, bad partition layout,
HTTPS/version checks, pending health, streamed progress, cancellation, failed
images, and retained state during a blocked worker stop. The SDK compile/link
fixture is `tests/ota_manager/firmware`; `verify_sdk.py` uses this workspace's
configured ESP-IDF tools and never flashes a device. Hardware TLS, reboot,
signature verification and power-loss recovery still require device testing.

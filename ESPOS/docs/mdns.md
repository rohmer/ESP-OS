# mDNS and DNS-SD

`mdns_service` advertises the configured device as `hostname.local` and can
publish up to four local server advertisements. It uses Espressif's actual
responder, not a DNS packet placeholder. The source is vendored at
`components/mdns_service/vendor/mdns`, tag `mdns-v1.15.1`, commit
`587888b46aa6a6fd31d69144a6d36079b7adcbb0`; `vendor/UPSTREAM.json` records the
archive hash and every retained original file hash. The upstream test/example
workspaces are excluded from firmware exports to limit Windows backup path
lengths. Upstream Apache-2.0 license and
copyright notices remain with the source. Builds do not fetch dependencies.

Select `libraries.mdns_service: true`. To configure application startup:

```yaml
services:
  mdns_service:
    enabled: true
    hostname: esp-os
    instance: ESP-OS
```

The hostname is one 1–63 byte ASCII letter/digit/hyphen label, without leading
or trailing hyphens. Enter `esp-os`, without `.local`. Instance names are 1–63
bytes. Both configuration strings and advertisements are copied into bounded
Grasp storage. A TXT entry permits a 32-byte key and 128-byte value; each service
permits four entries. Service types have at most 16 bytes, start with `_`, and
use `_tcp` or `_udp`, with a nonzero port.

Call `espos::mdns::Service::start(config, advertisements)` after creating the
default event loop and Wi-Fi STA interface. It subscribes to STA IP gained/lost
and Wi-Fi disconnect events and checks an existing address. It starts no
responder until an address is available. An address change stops the old
responder before advertising the new address; disconnect/lost IP stops it.
`networkChanged(ipv4)` provides the same transition for custom network managers.
`stop()` unregisters the wrapper's handlers and releases its responder.

Only one wrapper may own the Espressif process-wide mDNS responder. Application
start/stop/destruction must be serialized, and caller-driven `networkChanged`
must not race with destruction. SDK callbacks and status use an internal mutex.
Do not call start/stop from an mDNS SDK callback. Advertising failures are
available through the result and status without logging secrets.

Advertise services that actually listen on this device, for example `_https`
on its HTTPS port. An outbound MQTT broker connection is a client and must not
be advertised as an `_mqtt` server. mDNS is link-local discovery and does not
replace TLS, authentication, or unicast DNS. SDK probe/conflict resolution can
choose a suffixed hostname when another device owns the requested label.

The wrapper supports the default Wi-Fi STA IPv4 lifecycle. IPv6-only and custom
Ethernet interfaces require an application network adapter. Upstream responder
task/queue/service limits remain bounded by its Kconfig. Generated projects
disable the optional CLI and browse daemon; direct custom IDF builds should
set `CONFIG_MDNS_ENABLE_CONSOLE_CLI=n` if console is excluded. Register
`components/mdns_service/vendor/mdns` in `EXTRA_COMPONENT_DIRS` before `project()`.

The native fixture injects a deterministic responder and verifies copied
configuration, offline start, same-IP suppression, changed-IP stop/restart,
disconnect, backend error recovery, stop, and restart. It does not simulate LAN
multicast, name collisions, or radio hardware.

Primary upstream references:
[Espressif mDNS source](https://github.com/espressif/esp-protocols/tree/mdns-v1.15.1/components/mdns),
[mDNS API documentation](https://docs.espressif.com/projects/esp-protocols/mdns/docs/latest/en/index.html).

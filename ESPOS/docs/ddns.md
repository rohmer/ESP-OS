# DDNS: authoritative DNS registration

The optional `ddns` component lets an ESP-OS application register its current
address with an authoritative DNS server using RFC 2136. It updates a specific
DNS zone, rather than advertising through mDNS or configuring a recursive DNS
resolver. The application supplies the zone, complete hostname, numeric server
address and the address to publish.

Project Creator also offers an [automatic Wi-Fi service](network-services.md)
that publishes the station A record after connection and refreshes it on IP
changes or a configurable interval. Disable that automatic mode to keep the
caller-owned API below without creating boot workers.

## Enable and publish

Enable the optional DDNS library when generating your project, or add `ddns` to
your ESP-IDF application's `REQUIRES`. The component uses C++20 and the native
`lwip`, `esp_timer` and `esp_hw_support` components. It does not require Wi-Fi;
Ethernet and other IP interfaces work as well. It creates no service or boot task.

```cpp
#include <ddns/Ddns.h>

using namespace espos::ddns;
static SocketTransport transport;
static Client client(transport);

Result register_address() {
    Config config;
    if (!parseAddress("192.0.2.53", config.server.address))
        return {Error::InvalidAddress};
    config.zone = "devices.example.test";
    config.allowUnsignedUpdates = true; // Explicitly trust this LAN/server policy.
    config.ttlSeconds = 300;
    config.timeoutMs = 3000;

    Update update;
    update.hostname = "panel.devices.example.test";
    update.ipv4.action = Action::Replace;
    if (!parseAddress("192.0.2.20", update.ipv4.address))
        return {Error::InvalidAddress};
    return client.publish(config, update);
}
```

The example IP ranges are documentation addresses. Replace them with the DNS
server and the device's reachable address. The [complete ESP-IDF example](../examples/ddns/README.md)
obtains an interface address through ESP-NETIF.

Call from a network worker after IP acquisition. ESP-IDF event handlers should
queue that work and return promptly. Serialize calls to a single `Client`.
On an IP change, publish the new address; choose any periodic refresh policy in
your application. This component does not poll interfaces or start a scheduler.

## Updates and deletion

Each address family has an independent `Change`:

| Action | Effect |
| --- | --- |
| `Keep` (default) | Sends no change for this family. |
| `Replace` | Deletes this host's entire A or AAAA RRset, then adds one supplied address. |
| `Remove` | Deletes this host's entire A or AAAA RRset. |

Both families can be changed in one transaction. `Replace` deliberately removes
other addresses in that family's RRset: use a hostname owned exclusively by this
device. Other record types and other names are untouched. No prerequisite or
optimistic-concurrency feature is provided. Do not use a hostname that is a
CNAME: DNS update rules can ignore conflicting additions while reporting a
successful transaction. An acknowledgement is not a read-back verification.

```cpp
// Keep IPv4, replace IPv6.
Update update;
update.hostname = "panel.devices.example.test";
update.ipv6.action = Action::Replace;
if (!parseAddress("2001:db8::20", update.ipv6.address)) { /* handle invalid input */ }

// Remove IPv4 without touching IPv6.
update.ipv4.action = Action::Remove;
update.ipv6.action = Action::Keep;
```

The TTL controls DNS caching, not an ownership lease. Records remain on the
server until explicitly changed or removed. Clients may continue using cached
old addresses until their previous TTL expires. A device disappearing from the
network does not automatically remove its records.

## Server and security requirements

Use a server authoritative for the configured zone and configured to accept
dynamic updates. A public recursive resolver such as a DHCP-provided DNS cache
normally cannot update your zone. The library neither discovers the primary
server nor follows update referrals. An administrator supplies the endpoint.

This version sends unsigned, unencrypted DNS UPDATE messages. It provides **no
TSIG, SIG(0), DNSSEC signing, TLS, HTTPS provider API or credential storage**.
The explicit `allowUnsignedUpdates` opt-in defaults to false. There is no secret
parameter that could accidentally be sent as a plaintext password.

Limit the server's update permissions to a dedicated device zone and trusted
device addresses. Restrict network access using the server/firewall policy;
do not enable unrestricted updates from the Internet. IP filtering is not
cryptographic authentication. If the DNS server requires TSIG or Windows secure
dynamic updates, this version cannot authenticate to it; the server should reject
the request. Use a trusted authenticated gateway or a later authenticated client.

The client validates transaction IDs, QR/opcode, optional echoed zone/class/type,
compressed name structure, section bounds, RR lengths, trailing bytes and DNS
RCODE. Native connected sockets restrict replies to the configured server.
These checks detect malformed/mismatched traffic; they do not authenticate it.

## Transport, timeouts and outcomes

`Protocol::Tcp` is the default. Each publish opens a connection, uses DNS's
two-byte TCP length framing, reads one bounded response and closes the socket.
Nonblocking connect, send and receive share one monotonic deadline.

`Protocol::Udp` uses a connected UDP socket and a random transaction ID. There
is no EDNS negotiation: requests larger than 512 bytes go directly over TCP.
A truncated or oversized UDP response triggers one TCP exchange. Each exchange
has its own `timeoutMs` deadline, so fallback can take approximately twice that
value. There are no automatic retries for silence, rejection or other errors.
Unrelated UDP transaction IDs are ignored until the deadline.

The endpoint accepts numeric IPv4/IPv6 addresses only. DNS hostname resolution
is intentionally absent so it cannot introduce an unbounded resolver timeout.
For a link-local IPv6 server, set `server.scopeId` to the interface's numeric
scope index. Native IPv6 connections require ESP-IDF `LWIP_IPV6`; IPv4
connections similarly require `LWIP_IPV4`. Parsing an IPv6 record value and
publishing AAAA through an IPv4 server works even in IPv4-only SDK builds.
Zones/hostnames use ASCII DNS hostname labels; trailing dots and
case are normalized. Unicode names must already be converted to ASCII IDNA
form. Hostnames outside the zone and wildcard/invalid labels are rejected.

`Result` contains a local `Error`, DNS `rcode` and optional native socket error.
`errorName(result.error)` returns a static string view. `ServerRejected` preserves
the numeric RCODE (for example 5 REFUSED, 9 NOTAUTH, 10 NOTZONE). Success means a
well-formed acknowledgement with RCODE 0. A timeout or broken connection after
sending can mean that the server applied the update but the reply was lost.
The supplied replace/remove operations are suitable for an application retry;
the library does not claim failure rolls back a completed server transaction.

## Memory and lifetime

The client owns two fixed 2048-byte packet arrays. Encoding/parsing uses bounded
stack arrays and no C++ heap allocation, so there is no new dynamic ownership to
route through Grasp. Put a client in static or caller-owned storage. Reserve at
least 8 KiB of worker stack (12 KiB is a useful starting point), then measure
your application's stack high-water mark. A UDP transport uses an additional
2049-byte temporary datagram array to detect oversize replies.

DNS names are limited to 63 bytes per label and 255 bytes on the wire. Input
packets, response frames, section counts and compression traversal are bounded.
TLSF, PSRAM and board framebuffer settings are unrelated to this component.
The operating system owns socket and network-stack allocations and releases
them through its native close/cleanup functions.

## Validation and references

Run the [native suite](../tests/ddns/README.md). It checks exact request records,
family-specific replacement/removal, name boundaries, compression errors,
all response truncations, rejection codes, 20,000 malformed parser inputs,
UDP-to-TCP selection and real local TCP/UDP exchanges including timeouts.
These are codec and loopback transport tests, not a claim that a particular
DNS server, public provider or live ESP32 network has been tested.

Protocol sources: [RFC 2136, DNS UPDATE](https://www.rfc-editor.org/rfc/rfc2136),
[RFC 1035, DNS names and TCP framing](https://www.rfc-editor.org/rfc/rfc1035),
[RFC 3007, secure DNS update](https://www.rfc-editor.org/rfc/rfc3007).
Native networking follows the [ESP-IDF BSD sockets guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/lwip.html).

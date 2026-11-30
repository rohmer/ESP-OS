# Register an ESP-OS device in authoritative DNS

Enable `ddns` when generating the project. Add `ddns` and `esp_netif` to the
application component's `REQUIRES`, and compile `RegisterDevice.cpp` in that
component. Copy `RegisterDevice.h` into your application include directory.

After an interface has obtained an IPv4 address, queue work on an application
network task and call:

```cpp
auto result = example::register_device_ipv4(netif,
    "192.0.2.53", "devices.example.test", "panel.devices.example.test");
if (!result) {
    // Report ddns::errorName(result.error), result.rcode and result.nativeError.
    // Apply an application retry policy if appropriate.
}
```

Replace all example addresses/names with a zone and server that you control.
Do not block the ESP-IDF event-loop callback while publishing. A network worker
with a measured stack budget is required. The example uses static client storage;
serialize access if multiple interfaces/events can request an update.

This example **explicitly opts into unsigned, unencrypted RFC 2136** for a trusted
LAN. It supplies no credentials and cannot authenticate to a TSIG-only server.
Do not use an unrestricted Internet-accessible update policy. The device address
comes from ESP-NETIF; no public/NAT address detection is attempted.

See [DDNS documentation](../../docs/ddns.md) for IPv6, deletion, transport limits,
timeouts, server requirements and the meaning of a successful acknowledgement.

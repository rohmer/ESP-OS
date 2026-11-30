# Automatic network service contracts

Build this directory independently, or include it through `tests/startup`.
The tests compile the production controller in `main/NetworkServices.cpp` and
inject deterministic asynchronous DDNS and UPnP adapters. No live network or
radio traffic is used.

Eight scenarios cover invalid/unsigned configuration, hardware UUID stability,
waiting for a station IP, background readiness, 1,000 SSDP polls during a pending
DNS exchange, periodic refresh, bounded backoff/offline recovery, IP changes,
same-address reconnect, stale DNS completions, stop waiting for an in-flight
exchange and retained partial HTTP cleanup. The sibling real Aspect graph
suite adds both-profile network gates and prerequisite retention on stop error.

ESP-IDF compile/link verification covers the SDK task/event/protocol adapters;
these deterministic tests do not emulate the physical Wi-Fi stack.

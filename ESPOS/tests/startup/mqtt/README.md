# Configured MQTT startup contracts

Compile this directory with CMake/C++20, or build the parent startup suite.
Tests compile the production controller from `main/MqttStartup.cpp`.

Eight deterministic adapter cases cover configuration and plaintext-policy
validation, stable hardware IDs, IP and TLS-clock waits, bounded backoff measured
from a slow operation's completion, Agent join/release retention, transport
close ordering, partial start, IP changes and same-address reconnect.

Event-policy coverage uses the production typed helper with null/poison lost-IP
payloads, ignores another netif's GOT_IP and drives a same-address reconnect.

The ninth case uses the actual MQTT Client, private coreMQTT and Agent with the
independent in-process ScriptedBroker. It performs QoS1 publish/subscribe, runs
keepalive and audits transport calls for exclusive Agent-thread ownership while
the manager observes status. Stop must join before closing the borrowed client
and transport. No external network traffic is sent.

The sibling Aspect graph suite checks 512 profile/feature combinations and
MQTT's Wi-Fi/SNTP readiness dependencies and cleanup retention. Actual SDK builds
separately compile the manager task, resolver, ESP-TLS and event-handler adapters.

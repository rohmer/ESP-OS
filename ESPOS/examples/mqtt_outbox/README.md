# Persistent MQTT application snippet

Select `libraries.mqtt_outbox`. Mount a durable filesystem and create
`/fat/mqtt-outbox` before initialization. Merge `existingCompletion` into the
application's configured Agent completion observer without replacing other
observers. Run `workerIteration` on an application worker; enqueue/pump perform
filesystem I/O. After the Agent stops and joins, reset the borrowed Agent before
reconnecting. The Outbox outlives all callbacks.

Complete host drain/restart tests are in `tests/mqtt_outbox`; the complete SDK
compile fixture shared by the three network components is
`tests/http_service/firmware`.

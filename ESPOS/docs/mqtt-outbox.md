# Persistent MQTT outbox

Select `libraries.mqtt_outbox: true` to include the optional outbox and its
`mqtt_agent` dependency. Mount an application-owned filesystem first and create
an existing, dedicated directory. The component never formats a volume, erases
partitions, or removes unrelated files. Exactly one process/outbox owns a
directory. Its two reserved names are `outbox-0.journal` and `outbox-1.journal`.

```yaml
services:
  mqtt_outbox:
    enabled: true
    directory: /fat/mqtt-outbox
    max_bytes: 262144
    max_records: 256
    retry_ms: 1000
```

`Outbox::open(Config)` recovers the highest committed generation and pending
FIFO order. `enqueue(topic, payload, retain)` persists a QoS1 message while
offline or online. A successful return means the complete record passed
`fflush` and `fsync` (`_commit` on native Windows). An I/O failure faults the
open instance; stop its users, close/reopen and inspect recovery rather than
assuming failure means no bytes reached storage. Topic and payload are copied
to durable storage before returning. Topics use the same MQTT UTF-8 restrictions
as the existing client and are at most 255 bytes; payloads are at most 1024
bytes, matching the Agent's bounded command contract.

Storage is capped at 4096–16777216 configured bytes across both journals.
Each generation has half that budget, leaving a full bounded workspace for
compaction. Usable pending capacity is therefore approximately half
`maxStorageBytes`, minus headers and per-record overhead. `maxRecords` is
1–4096. No old pending message is evicted when full: enqueue returns `Full`.
The default 256-KiB total cap permits roughly 128 KiB of active journal data.
The caller provisions enough mounted free space for the two files. File data
is not encrypted or authenticated; CRC32 detects accidental damage.

The on-disk format uses explicit little-endian fields, a checksummed/versioned
32-byte generation header, and length/checksum-protected 32-byte record headers.
Record types are message, acknowledged head, and committed snapshot. Startup
scans and compaction stream fixed 512-byte chunks, with no RAM-sized index or
bulk journal load. The current sequence/acknowledged head and record count are
constant-size state. Each publish temporarily uses one Grasp buffer containing
only that bounded topic/payload.

Compaction writes pending records to the alternate generation and fsyncs its
final commit before selecting it. The previous generation remains intact until
it is reused. A partially written generation without its commit is ignored;
an incomplete first empty-generation prefix (before any enqueue can succeed)
is recreated safely; an incomplete active append is truncated to its last verified record and
synced. Fully present malformed lengths, checksum errors, impossible sequence
order and committed corruption fail closed with `Corrupt`, without automatic
erase or silently dropping records. Hardware/media corruption can therefore
require application-directed recovery. Stable storage and a filesystem whose
fsync actually flushes data/metadata are required; this cannot compensate for
a card that falsely reports durable writes. The normal ESP FatFs `f_sync`
backend updates file/directory metadata as part of VFS fsync.
Recovery assumes a remount preserves previously synced files; repairing damaged
filesystem metadata is outside the journal's recovery contract.

`pump(agent)` belongs on an application worker and performs journal I/O. It
borrows an already-connected Agent and submits at most one QoS1 publish at a
time. The MQTT client's network buffer must fit the largest queued message
(the default 4096-byte buffer does). Retain is preserved. Pending order is
preserved across restart/reconnect. Do not publish queued outbox entries
directly on the Client while the Agent owns it.

Forward the existing Agent completion callback to
`outbox.observeCompletion(completion)`, then keep the application's other
completion work. The observer does only a bounded lock-free SPSC mailbox copy:
no file operations, blocking mutex, client calls or callback replacement. The
single producer is that Agent worker. The next pump consumes the completion
and persists an acknowledgement only for the exact in-flight command ID with
both Agent and MQTT success. The observer ignores completions while no outbox
publish is being submitted or awaited. A 16-entry observer overflow retains
an uncertain in-flight record and returns `CompletionOverflow`; stop/join the
Agent and reset it before replay if its completion was dropped. This preserves
the one-in-flight bound. Failed or
timed-out commands remain pending. After the old Agent has joined, call
`resetAgent()` before supplying a replacement on reconnect. Outbox open/close
and destruction must not race with callback producers or other methods.
Enqueue, pump, status, and reset serialize their ordinary shared state.

The broker can acknowledge just before power loss, before the local ACK
journal is durable. That message is deliberately retried. This is at-least-once
delivery; duplicates are possible after power loss, lost broker ACKs, observer
overflow or reconnect. Consumers should use application message IDs for
deduplication. The returned local sequence is not injected into the MQTT body.
The outbox does not promise exactly-once delivery, transactional broker/flash
commits, retained broker sessions, or automatic reconnection.

Native controlled tests use the real MQTT client/Agent with the scripted broker
and real host files. They cover restart/FIFO state, torn append recovery,
checksum corruption, quota rejection without eviction, successful QoS1 drain,
lost ACK/reconnect retention and repeated capped compaction. They do not model
physical flash/card failure or wear. Keep high-volume ephemeral telemetry out
of a persistent queue when flash endurance matters.

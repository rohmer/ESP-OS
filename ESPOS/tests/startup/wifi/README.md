# Wi-Fi startup contracts

Build the production `main/OOBE_AP.cpp` against a narrow native SDK fake:

```sh
cmake -S ESPOS/tests/startup/wifi -B build/startup-wifi-native -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-wifi-native --config Release
ctest --test-dir build/startup-wifi-native -C Release --output-on-failure
```

C++20 is required. The suite treats compiler warnings as errors. Eleven cases
exercise station readiness, provisioning readiness, deadlines, native failures,
rollback, restart, and an unavailable radio backend. They check that:

- Starting the SDK driver does not count as readiness. A station needs GOT_IP
  for the owned interface and a nonzero current SDK address.
- A provisioning AP needs its actual AP_START event and all three HTTP routes.
  The original `/`, `/scan` and `/connect` routes remain available.
- A saved connection waits at most 25 seconds before falling back to the AP.
  AP_START has a further 5-second deadline; tick wraparound is handled.
- Startup errors remain visible through repeated polling and never count as
  ready. Fallible netif creation avoids aborting convenience constructors.
- Rollback stops owned HTTP/Wi-Fi resources, removes registrations and destroys
  netifs. Failed cleanup retains ownership for an explicit retry.
- Shared NVS/TCPIP/default event-loop infrastructure and fixed event storage
  survive service stop. Subsequent startup can use the existing default loop.
- The atomic `wifi_station_has_ip()` snapshot follows owned GOT_IP, disconnect
  and lost-IP events after startup without an Aspect poll or netif dereference.
  Foreign events and retired callbacks cannot restore readiness after stop or
  affect a later registration. Concurrent snapshot readers remain safe while
  stop destroys the owned interfaces.

`start_wifi_service()` accepts startup; `poll_wifi_service()` advances it.
`ESP_ERR_NOT_FINISHED` is pending, `ESP_OK` is ready, and other results are
terminal errors. Aspect is responsible for scheduling polls and its overall
deadline. `stop_wifi_service()` is a task-context rollback API and may wait for
an active HTTP request to complete its bounded connection attempt.

These tests validate the adapter's state and ownership rules. They do not test
radio association, DHCP, physical connectivity or browser behavior on a board.

The pending-credential cases additionally exercise
`queue_wifi_credentials(ssid,password)`. It writes the separate version-1
`espos_wifi/pending` blob and leaves the live connection and verified
`espos_wifi/credentials` record intact. A later explicit reboot tries the
candidate first. Matching station association plus a current owned IP promotes
it; a disconnect or 25-second deadline discards that candidate and tries the
previous verified/legacy station before provisioning. Promotion commits the
verified blob before deleting the pending key, so an interruption between those
operations can only cause the same working candidate to be tested again.

Tests cover failed commits, corrupt pending data, concurrent queue submissions,
a newer queued candidate surviving an older attempt, stop/restart retention,
and tested portal/graphical credentials superseding pending preferences. The
graphical worker executes the same promotion/fallback path without network or
NVS work on the LVGL task. The complete standalone suite has 36 cases. These
are deterministic SDK-fake tests, not physical power-cut or radio tests.

When built with the LVGL startup adapter, `set_wifi_graphical_provisioning(true)`
selects station-only on-screen provisioning. A static 6 KiB FreeRTOS worker owns
SDK scan, association and credential-saving operations; callbacks from LVGL only
exchange bounded snapshots/requests. No extra AP or HTTP task is started. An
existing connection is reused; a missing or failed saved connection opens the
network list. The GUI can wait indefinitely for the user, while scans have a
15-second deadline and each association attempt has a 25-second deadline.

Thirteen `GraphicalWifi_*` cases exercise the production worker iteration without
scheduling a real host RTOS task: saved connection, deduplicated RSSI-sorted
networks, open/secured selection, wrong-password retry, NVS failure, scan and
association deadlines, 32-byte SSIDs, 64-hex PSKs, live disconnection, stopped
callbacks and a stale IP from another SSID. `poll_wifi_service()` does not become
ready merely because GOT_IP arrived: association must match the submitted SSID
and saving must succeed. A successful GUI connection continues without a reset.
The worker remains available for subsequent disconnect/retry and is parked
before teardown; timeout retains native resources for a later stop retry.

The NVS fake retains committed blobs independently of driver/RAM configuration.
Reboot tests provision through both the real GUI backend and the real HTTP
handler, discard runtime state, then restore only NVS. Open networks, 32-byte
SSIDs, full 64-hex PSKs, malformed/truncated/oversized records, and read/open/
write/commit failures are covered. No test expects a storage-mode switch to
persist credentials; the driver stays in RAM mode and successful saves require
an explicit `nvs_commit()`.

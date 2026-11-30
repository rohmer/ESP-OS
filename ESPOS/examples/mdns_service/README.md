# mDNS application snippet

Select `libraries.mdns_service` in an ESP-OS project and copy `main.cpp`'s
function into application code. Initialize Wi-Fi and its default event loop,
start an actual HTTPS server, then call `advertiseListeningHttpsServer()`.
The configuration is copied; the static service owns its event registrations.

For a complete buildable SDK fixture exercising this component, see
`tests/http_service/firmware` and its build command in `tests/http_service/README.md`.

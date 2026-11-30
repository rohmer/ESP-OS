# HTTP and HTTPS service

`http_service` provides an ESP-IDF `esp_http_client` streaming client and
`esp_http_server` / `esp_https_server` listener. Select
`libraries.http_service: true`; the library does not create a listener until
`Server::start` or configured service startup is enabled.

The client accepts HTTP(S) URLs, a method, an optional borrowed request body,
and a streaming body sink. It uses fixed 1024-byte read chunks and never
accumulates the response. Limits are explicit: URL 1023 bytes, request body and
response limit up to 16 MiB, timeout 1–60000 ms, content type 95 bytes. The
default response limit is 64 KiB. Known oversized responses are rejected before
reading the body; chunked/unknown-length responses are checked before each sink
call. A false sink return cancels and cleans up the SDK client. HTTP status is
returned separately from transport success, so callers inspect `result.status`.

HTTPS requires an explicit CA PEM or enabled ESP certificate bundle. Hostname
verification remains enabled, redirects remain disabled, and URL userinfo is
rejected. Certificate dates require correct system time. Certificate bundle
selection needs `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y`. Plain HTTP requires
`Request::allowPlainHttp=true`. Every blocking SDK I/O step receives the
remaining request deadline; SDK resolver/connect implementation details can
affect exact wall-clock cancellation. Call the synchronous client on a worker,
not the display/event loop.

Server startup copies its token, certificate, key and up to 16 route paths.
Certificates/keys are at most 64 KiB each; TLS startup parses them and checks
that the private key matches the server certificate before opening a port.
Invalid identities fail startup. TLS uses the SDK server implementation and
does not substitute a self-signed identity or disable client-side trust checks.
The private-key and token copies are wiped before Grasp frees them. SDK-owned
TLS/parser memory retains its native allocation contract.

Every application route requires `Authorization: Bearer <token>`, including
status and reads. Tokens contain 32–96 printable ASCII bytes without whitespace;
comparison checks a fixed 96-byte window and the exact length. Tokens,
authorization headers, request bodies, and private keys are never logged by
this component. Missing/wrong authentication is rejected before request-body
allocation/read or application callback execution. Rejections close the SDK
session so unread bodies cannot enter a following request.

Defaults are 4096 request bytes, 65536 response bytes, 5-second socket I/O
timeouts, three sockets and a 12288-byte SDK worker stack. Configurable ceilings
are 65536 request bytes, 16 MiB response bytes, 60-second socket waits, seven
sockets and a 65536-byte stack. The SDK exchange checks a total I/O deadline
between reads/writes as well as applying per-socket waits; one currently blocked
SDK operation can extend the deadline by at most its socket wait. A server worker
runs handlers serially. Handlers
should perform bounded work and stream through `Responder`, whose byte limit
also applies to file/crash output. Limits apply to raw response bytes, not a
compressed representation. No compression or unbounded JSON parser is added.

`startRest(config, hooks)` registers only supplied hooks:

| Hook | Methods and path |
| --- | --- |
| status | `GET /api/status` |
| settings | `GET` and `PUT /api/settings` |
| files | `GET /api/files` |
| crash | `GET /api/crash` |

All hooks receive a borrowed method/path/query/body view and a bounded
`Responder`; these views expire on callback return. The wrapper finishes a
successful response. A failing hook gets an HTTP 500 response if it has not
started streaming; a streaming failure closes the connection. Hooks own schema
validation, authorization within the authenticated administration role,
settings version checks, safe file allowlists, path decoding, and crash-store
integration. File uploads, arbitrary filesystem access, and anonymous writes
are not provided. `Server::configure/dispatch` exercise the identical routing
and security core without opening sockets, for native controlled fixtures.

Configured startup accepts a port, TLS switch, server certificate file,
private-key file and token file. TLS is recommended when the network is not
trusted; explicitly choosing plaintext sends the bearer token over plaintext.
Keep private files outside source control. An example service configuration:

```yaml
services:
  http_service:
    enabled: true
    port: 443
    tls: true
    server_certificate: private/server.pem
    private_key_file: private/server-key.pem
    token_file: private/admin-token.txt
```

Listeners own an SDK task; clients do not create tasks. Application lifecycle
calls and destruction are externally serialized. Handler contexts outlive a
successful `stop()`, which joins the SDK listener. Never stop/destroy the server
inside its handler; ask an application manager to do it. A failed stop retains
storage and handles so the caller can retry. Mutating settings and retrieving
crashes/files are optional hooks and require the same bearer token.

Native tests cover unauthenticated body rejection, exact-token matching,
method/path routing, request and response limits, response-header injection,
failed reads, HTTP/TLS policy preflight, and the production SDK client branch
against controlled stream/time/cleanup fixtures. Actual TLS handshakes and
radio sockets require the SDK/hardware integration environment.

Primary SDK references:
[HTTP client](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_http_client.html),
[HTTP server](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_http_server.html),
[HTTPS server](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_https_server.html).

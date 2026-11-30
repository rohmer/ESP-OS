# HTTP application snippets

Select `libraries.http_service`. Copy these functions into application code,
provide a matching server certificate/private key and a random 32–96 byte
administration token, and keep the Server alive until its stop succeeds.
`fetchOnWorker` requires the CA that signs the HTTPS server's identity.
Application callbacks consume chunk views before returning.

The full buildable SDK compile fixture is `tests/http_service/firmware`;
native routing/security and streaming fixtures live in `tests/http_service`.

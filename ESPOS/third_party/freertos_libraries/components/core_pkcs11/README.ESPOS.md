# corePKCS11 software provider

This optional ESP-IDF component builds the original FreeRTOS corePKCS11 3.6.4
software provider, common API and PKI helpers. Include `core_pkcs11.h` and use
the standard `C_GetFunctionList` entry point. Including the library starts no
task, network connection, credential provisioning or key generation.

ESP-IDF 6.1 uses Mbed TLS 4, while this upstream provider uses Mbed TLS 3 APIs.
The component therefore contains a private, minimal Mbed TLS 3.6.8 compatibility
implementation. It contains cryptography and certificate parsing, without a TLS
protocol stack or PSA key store. Its headers and configuration are private.
After compilation, `namespace_crypto.py` prefixes every actual externally
defined `mbedtls_*` and `psa_*` symbol and rewrites corresponding references.
It rejects unresolved crypto imports or unprefixed exports, keeping the SDK
crypto ABI intact. This target disables LTO so object symbol rewriting remains
reliable even when the rest of an application enables LTO.

`DEPENDENCIES.json` records the verified official compatibility archive and
OASIS PKCS #11 header revision. Upstream source bytes and licenses are retained.
The compatibility dependency must receive security updates independently of
the ESP-IDF crypto library.

The ESPOS PAL stores the upstream eight credential roles in the `core_pkcs11`
namespace of the default NVS partition. Labels are the upstream configurable
TLS private key/public key/certificate, code verification key, HMAC/CMAC key,
and claim private key/certificate labels from `core_pkcs11_config_defaults.h`.
Unknown labels are rejected. A single NVS blob holds each role; writes and
deletions are committed before success is returned. Initialization never erases
existing NVS data. Credentials survive session closing and normal reboots.
The PAL limits a stored object to 8192 bytes and uses the same private/public
classification as the upstream PAL. Returned buffers are zeroed before freeing.

This is software key storage, not a hardware secure element. Enable NVS/flash
encryption in the application's board configuration when encrypted storage is
required. The provider uses the same ESP hardware RNG API as ESP-IDF's crypto
port; applications generating credentials must meet ESP-IDF's documented
hardware entropy prerequisites. The upstream compatibility PIN is not an
access-control boundary for software storage. No real credentials are supplied.

Applications initialize the provider once before concurrent use and finalize
it only after sessions have closed. FreeRTOS mutexes protect its crypto contexts
and persistent PAL operations. SDK networking crypto continues using ESP-IDF's
own Mbed TLS 4 components.

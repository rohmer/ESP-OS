# ESP-OS LwM2M integration license

The ESP-OS C++ facade, platform adapters, examples, documentation and integration
tests outside `vendor/` are provided under the MIT License below.

The unmodified Eclipse Wakaama source under `vendor/wakaama/` retains its own
copyright notices and dual license, `EPL-2.0 OR BSD-3-Clause`. This integration
selects its **BSD-3-Clause** option. The included Contiki Erbium CoAP code also
retains its BSD license. Keep the vendor licenses and notices when distributing
this component:

- [Wakaama BSD license](vendor/wakaama/LICENSE.BSD-3-Clause)
- [Wakaama alternative EPL license](vendor/wakaama/LICENSE.EPL-2)
- [Wakaama notices](vendor/wakaama/NOTICE.md)
- [Erbium CoAP license](vendor/wakaama/coap/er-coap-13/LICENSE)

Native DTLS builds also include the original **Mbed TLS 3.6.8** release under
`vendor/mbedtls`. Its [license](vendor/mbedtls/LICENSE) offers Apache-2.0 or
GPL-2.0-or-later; this integration selects **Apache-2.0**. Preserve its original
file notices and [framework license](vendor/mbedtls/framework/LICENSE).
[TLS source provenance](TLS_UPSTREAM.json) records the release archive and
original file hashes. ESP-IDF DTLS uses the SDK's Mbed TLS provider and retains
that provider's licenses and allocation contracts.

## MIT License

Copyright (c) 2026 ESP-OS contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

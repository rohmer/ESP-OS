# Historical generated-project migration fixtures

These are archived stock files from the generator versions used by the older
`my_espos` project. They are test inputs, not deployment sources. Regeneration
replaces recognized originals with the current Aspect startup and pinned
AdvancedKeyboard dependency adapters, with backups.

`manifest.json` records exact provenance, SHA-256, raw and LF/CRLF fingerprints.
The trie CMake matches the committed historical UI Creator deployment template;
the Full entry point and Wi-Fi file match the committed pre-Aspect sources.
Their mixed line endings are intentional. The older main CMake is an exact
pre-library stock version already recognized by the generator's legacy list.
The peripheral CMake is the earlier stock analog-driver integration, also
already present in the legacy catalog, with mixed line endings preserved.

The four `Keyboard` fixtures match the generated Creator regeneration/QEMU QA
project archived at `build/creator-regen-qa/regeneration_qemu_smoke` on November
24, 2026, byte for byte. Its `project.json` SHA-256 is
`313bf0dc6267bdd772a98b6ecd33145055599fd5b0b3a297af865cdb7129f5b0`;
each fixture's SHA-256 and LF/CRLF fingerprints are recorded in the manifest.
The CrowPanel driver and widget CMake also match independent earlier S3/P4
Creator exports, and the QEMU driver matches the committed historical deployment
template. These snapshots include the pre-Grasp display allocator and the
earlier keyboard dependency rules.

Graphical migration recognizes the keyboard build, board/QEMU adapters and
`Keyboard/AdvancedKeyboard/CMakeLists.txt` component wrapper together. The
wrapper receives ownership tracking and selects runtime sources and headers
from the current pinned checkout. Existing copied runtime/model files and
unknown user files stay preserved; they are not restored as maintained sources.

The two exported `Serialization` header fixtures, `ObjectSerializer.h` and
`LVCheckBox.h`, differ from their committed canonical declarations only in the
JSON include. The manifest records the canonical paths beneath
`ESPOS/tools/LVGL_UI_Creator/LVSerial/Serialization`, commit
`df0ba4c7b6cec7aef1d01fe6d319b7c458ead433`, and canonical/fixture SHA-256 values.
Migration redirects the obsolete vendor include to the existing shared
Grasp-backed `Json.h`, preserves declarations and saves exact original bytes.
Headers already using the provider stay preserved; a customized header with
the obsolete include requires a merge before regeneration changes any files.

Tests also exercise canonical LF, CRLF and mixed variants. Only known content
is recognized after CRLF-to-LF normalization; meaningful edits and lone carriage
returns remain custom. Runtime/model source copies are not restored or synced.

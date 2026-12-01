# ESP-OS 0.9.6.1

- Add default-enabled, remembered offensive-word removal to trie generation in
  ESP-OS tools, Corpus Workbench, VS Code and LVGL UI Creator. Selected-language
  words and phrase spans are excluded before all n-gram counting; cache identities
  follow the option and list contents.
- Ship the curated language lists and attribution in the canonical keyboard
  dependency, making clean builds reproducible. Both consumers pin the published
  dependency revision.
- Include the VS Code project/device workbench, QEMU debugging, tracing, library
  documentation/examples and corpus/model launchers developed since the initial
  ESP-OS source release.
- Publish the remaining required SPI, TWAI, TWAIController and UART repositories
  so recursive source checkouts have all pinned components. TWAIController's
  isolated tests declare their test-only peers.
- Package actual installers only. Keep portable/source archives, build trees,
  logs, checksums and test reports outside the installer distribution.
- Include the standalone Corpus Workbench installer in both project releases,
  with its corpus collection, trie generation, fuzzer, GBU tester and keyboard
  simulator tools. VS Code can open the installed Workbench without building it.

The overall release and Git tags are **0.9.6.1**. VS Code requires SemVer, so its
installer uses **0.9.6+1** internally while retaining **0.9.6.1** in its release
metadata and filename. Install the VSIX using **Extensions: Install from VSIX**,
then reload VS Code. The LVGL UI Creator setup installs the companion editor.

Existing trie files need regeneration to apply the offensive-word option. The
lists are reviewable starter vocabularies; their source and language notes are
included with the tools.

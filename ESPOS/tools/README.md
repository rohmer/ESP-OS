# ESPOS host tools

Open [CorpusWorkbench.sln](../../CorpusWorkbench.sln) from the workspace root to work with the Windows tools in Visual Studio. [Corpus Workbench](CorpusWorkbench/README.md) provides one UI for collecting corpora, generating tries, and testing predictions.

| Area | Projects | Purpose |
| --- | --- | --- |
| Main application | [CorpusWorkbench](CorpusWorkbench/README.md) | Hosts the collection, generation, and correction tools. |
| Firmware project creation | [ESPOSProjectCreator](ESPOSProjectCreator/README.md) | LVGL desktop UI for selecting a board and firmware features, then exporting a standalone ESPOS project. |
| Visual Studio Code | [ESP-OS Tools](ESPOSVSCode/README.md) | ESP-OS sidebar, native ESP-IDF build/flash/monitor tasks, YAML assistance, QEMU and desktop-tool integration; install from its local VSIX. |
| Application tracing | [ESPOSTrace](ESPOSTrace/README.md) | LVGL desktop timeline, CPU usage, event inspection and serial capture for ESP-OS firmware. |
| Corpus collection | [CorpusCrawler](CorpusCrawler/README.md), [WikipediaCorpus](WikipediaCorpus/README.md) | Extract sentence corpora from web pages and compressed Wikipedia XML. |
| Trie generation | [NgramTrie](NgramTrie/README.md), [NgramTrie.UI](NgramTrie.UI/NgramTrie.UI.csproj), [NativeTrieGenerator](NativeTrieGenerator/README.md) | Build weighted n-gram tries with the managed or native generator. |
| Prediction and correction | [NgramTrie.Reader](NgramTrie.Reader/NgramTrie.Reader.csproj), [GBUTest](GBUTest/README.md), [KeyboardSimulator](KeyboardSimulator/README.md) | Read models, score corrections, and simulate keyboard input. |
| Testing UIs | [GBUTest.Fuzzer](GBUTest.Fuzzer/GBUTest.Fuzzer.csproj), [GBUTest.UI](GBUTest.UI/GBUTest.UI.csproj) | Generate sentence pairs and run GBU tests and threshold regression. |
| Validation projects | [CorpusLanguageTests](CorpusLanguageTests/README.md), [KeyboardSimulator.Tests](KeyboardSimulator.Tests/KeyboardSimulator.LanguageTests.csproj), [KeyboardParity](KeyboardParity/README.md) | Check language handling and desktop/firmware prediction parity. |

ESPOS Project Creator is a native C++17/CMake application. The solution exposes
its source under **Firmware → Project Creator**. Build it separately from the
.NET projects. From the workspace root on Windows, with the Visual Studio C++
desktop tools, CMake, and Ninja installed:

```powershell
./ESPOS/tools/ESPOSProjectCreator/scripts/build.ps1
./ESPOS/tools/ESPOSProjectCreator/scripts/run.ps1
```

Its default executable is `ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe`.
Windows uses LVGL's Win32 backend; Linux and macOS builds use SDL2. See the
[tool guide](ESPOSProjectCreator/README.md) for platform dependencies, CMake
presets, offline LVGL source selection, and core-only tests. The UI saves
choices, previews board settings, and reports progress while a cancellable
worker exports firmware source and build presets to a separate directory.

The grouped Python utilities are in `tools/python`.

- [espos_config.py](python/espos_config.py) validates YAML and generates firmware configuration.
- [ngram_model.py](python/ngram_model.py) provides the Python n-gram generator.
- [build_ngtr_index.py](python/build_ngtr_index.py) builds an NGIX lookup index.
- [pack_ngram_partition.py](python/pack_ngram_partition.py) packs a trie and index into a flash-partition image.
- [requirements.txt](python/requirements.txt) lists the Python dependencies.

The short Python entrypoints directly in `tools` forward existing commands and imports to these implementations. Configuration tests live in [tests/python](../tests/python/test_espos_config.py).

Run Python commands from the ESPOS firmware project folder.

```powershell
python tools/python/espos_config.py validate espos.yaml
python -m unittest discover -s tests/python -p test_espos_config.py
```

Shared keyboard definitions are in [Keyboards](../Keyboards/README.md), and reusable trie files are in [Trie](../Trie). The [trie format reference](../docs/ngram-trie-format.md) describes the NGTR, NGIX, and flash-partition formats. Each desktop project's `bin` and `obj` directories contain its build output and local development files. The original OpenNLP collection profiles use the [Corpus Crawler setup](CorpusCrawler/README.md).

# N-gram trie binary format

## Windows desktop app

Build the desktop app with `dotnet build tools/NgramTrie.UI/NgramTrie.UI.csproj -c Release` from the ESPOS project folder. Open `tools/NgramTrie.UI/bin/Release/net8.0-windows/NgramTrie.UI.exe`, add or paste one corpus folder per line, choose the output file, and click **Generate trie**. The app reads `.txt` files from the listed folders and combines them into one trie. **Include subdirectories** is checked by default. Clear it to use only files directly inside the listed folders. Progress covers counting, ranking, trie construction, and writing. The time remaining is an estimate based on elapsed time and progress through those phases.

The desktop app remembers its folders, output path, and generation settings between sessions. **Keep counts on disk** is enabled by default. This mode uses a temporary `.ngram-*.sqlite` working database beside the output file and removes it when the run exits normally. It uses less memory and can take longer. The trie itself still uses memory in proportion to its output size, so use a byte budget to bound that part of the run. The equivalent CLI flag is `--low-memory`.

Enable **Compact trie (NGTR v3)** to fit more entries in the file. The Keyboard Simulator can load either version. Leave the box clear for ESP32 firmware that expects version 2.

## Command-line tool

Build the C# generator with `dotnet build tools/NgramTrie/NgramTrie.csproj -c Release` from the ESPOS project folder. Run it with one or more corpus directories or files. Use `--no-subdirectories` to scan only the listed directories, `--file` to select a single file, and `--workers` to control parallel counting. The default worker count is the number of logical processors visible to the runtime. The generator parallelizes across files and splits large single files into batches of lines.

```powershell
.\tools\NgramTrie\bin\Release\net8.0\NgramTrie.exe D:\Corpus --workers 8 --trie-size 262144 --trie-output model.ngtr
```

The Python generator is also available as `python tools/python/ngram_model.py path/to/corpus --trie-output model.ngtr`. The `--unigrams`, `--bigrams`, and `--trigrams` limits control which paths are inserted. Add `-o model.json` to export both formats in one run.

Use `--trie-size BYTES` to cap the size of the binary file. The C# generator defaults to version 2 with a 40-byte minimum. `--compact` writes version 3 with a 20-byte minimum. With a byte budget, the generator considers the preferred count for each order first, then continues with the remaining candidates. In each round it considers four unigrams, one bigram, and one trigram from the active orders, each ranked by frequency. A limit of `0` disables that order. The size check accounts for shared UTF-8 prefixes and both copies of unigram paths. The result can be smaller than the budget when the next path requires more bytes than are available. The JSON export uses the same selection when a budget is set.

## Word lists

Choose **Corpus language** in the desktop app or pass `--language` on the C# command line. Bundled word lists cover English (`en`), Spanish (`es`), French (`fr`), German (`de`), and Greek (`el`). Each uses its own bundled word list. Weights come from the selected corpus. [Word list sources and licenses](../tools/NgramTrie/Wordlist/LICENSE.md)

The additional Unicode language profiles are described in the [generator documentation](../tools/NgramTrie/README.md).

English is the default and uses the bundled `words_alpha.txt` from [dwyl/english-words](https://github.com/dwyl/english-words/blob/20f5cc9b3f0ccc8ce45d814c532b7c2031bba31c/words_alpha.txt). The CLI accepts `--wordlist FILE` for a custom UTF-8 list with one word per line and `--no-wordlist` to bypass filtering. A non-English `--language` selection requires its bundled list.

The generator matches words regardless of case and resets the n-gram context when it encounters an excluded word. Every word in a unigram, bigram, or trigram must appear in the active list. The non-English profiles normalize composed and decomposed accents. French matches both straight and curly apostrophes to the list's straight apostrophe. German preserves `ß` and Greek preserves final `ς` in output.

Readers can traverse these spellings as UTF-8 paths. The Keyboard Simulator shares the generator’s normalization and chooses it from the active keyboard profile. Other clients should apply the normalization of the language used to generate the trie before looking up words.

Both generators cache per-file counts for all three n-gram orders. Adjusting the trie budget or n-gram limits reuses those counts. The C# generator keeps its cache in `%LOCALAPPDATA%\espos-ngram-dotnet` on Windows and matches files by path, size, and timestamps. Filtered counts are keyed by the word list's SHA-256 and recounted when the list changes. Disk-backed caches have hashed filenames ending in `.grams.sqlite` and are separate from the compressed in-memory-mode caches. The Python generator uses `%LOCALAPPDATA%\espos-ngram` or `~/.cache/espos-ngram`. Use `--cache-dir PATH` to choose a location or `--no-cache` to recount all files for a run.

## File layout

The file starts with a 16-byte header followed by `node_count` records. Fixed-width integers are unsigned and little-endian. Offsets below are in bytes.

| Header offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | Magic bytes `NGTR` |
| 4 | 4 | Format version, `2` or `3` |
| 8 | 4 | Node count, including both roots |
| 12 | 4 | Node record size, `12` for v2 or `0` for the variable-length v3 records |

### Version 2

| Node offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | First child index, or zero for a leaf |
| 4 | 4 | Mass, the sum of retained counts for all paths starting with this prefix |
| 8 | 2 | Child count |
| 10 | 1 | Incoming UTF-8 byte, zero for either root |
| 11 | 1 | Reserved, zero |

Read node `i` at `16 + 12 * i`. An ESP32 reader can traverse v2 in place. Validate the header and file length using 64-bit arithmetic and validate child ranges before seeking to them.

### Version 3

Read records in breadth-first order following the header. Each record starts with an incoming UTF-8 byte, zero for the roots, followed by an unsigned LEB128 integer with `(child_count << 1) | has_terminal_count`. If its low bit is set, read another unsigned LEB128 integer for the positive terminal count at this node. Otherwise the terminal count is zero. LEB128 stores seven data bits per byte, least significant group first, with the high bit set when another byte follows. Integers fit in 32 bits, so they occupy at most five bytes.

Start the next-child index at 2. For each record with children, assign the next `child_count` indices to it and advance the index by `child_count`. Leaves have no child range. The final index must equal `node_count`. Compute mass by iterating backwards over the records and adding each node's terminal count to the sum of its children's masses. Both formats represent the same weights. The C# reader expands v3 to fixed-width records in memory. The file size cap is a storage limit.

In both versions, the combined trie starts at node 0 and the unigram-only trie starts at node 1. Each node's children occupy one contiguous range, sorted by incoming byte. A space between words is byte `0x20`. Non-ASCII characters use one transition per UTF-8 byte. A path spells the same case-folded tokens used in the JSON model.

### NGIX v1 flash index

The firmware reader uses a separate lookup index for an immutable NGTR v3 model. Generate it with `python tools/python/build_ngtr_index.py model.ngtr model.ngix`.

| Offset | Bytes | Field |
|---:|---:|---|
| 0 | 4 | Magic bytes `NGIX` |
| 4 | 4 | Index version, 1 |
| 8 | 4 | Complete NGTR file length in bytes |
| 12 | 4 | NGTR node count |

The integers in the header and checkpoints are unsigned and little-endian. The header is followed by one 12-byte checkpoint per 32-node block, with a final checkpoint for any partial block. Each checkpoint contains three 32-bit integers in order.

1. Absolute byte offset of the block's first record within the NGTR file.
2. Next unassigned BFS child index before reading that record. This value starts at 2 and advances by each decoded node's degree, including at block boundaries with leaf records.
3. Byte offset into the mass stream before reading that record, relative to the start of the stream.

The mass stream follows the checkpoints. It stores the exact subtree mass of each nonleaf in BFS order as canonical unsigned LEB128. A leaf uses its NGTR terminal count as its mass, including the empty roots with zero mass. The firmware checks checkpoints, tree ranges, and exact mass sums while opening the flash ranges. A lookup then scans at most one checkpoint block to decode its starting node, and can continue sequentially across a child range.

## C# reader

Reference `tools/NgramTrie.Reader/NgramTrie.Reader.csproj` from a .NET 8 or later test project. `TrieModel.Load` reads from a file or stream, and `TrieModel.Parse` accepts an in-memory binary fixture. The reader validates the header, record lengths, tree structure, child ordering, and masses.

```csharp
using NgramTrie.Reader;

var trie = TrieModel.Load("model.ngtr");
var firstWord = trie.GetWordProbability((int)TrieRoot.Unigrams, "cat");

if (trie.FindPrefix("the ") is int nextWord)
{
    var catProbability = trie.GetWordProbability(nextWord, "cat");
    var nextBytes = trie.GetTransitions(nextWord);
}
```

String lookups expect the corpus's normalized tokens. Use the byte overload of `FindPrefix` or `FindChild` to inspect individual UTF-8 transitions. `GetTerminalCount` gives the retained count for an exact path. Probability methods return `null` for a zero-mass starting node.

Use `FollowFrom` to extend an existing lookup with normalized UTF-8 bytes. Autocorrect resolves the bigram and trigram context nodes once per query, then follows each candidate from those nodes.

## ESP32-S3 port

The checked-in build profile targets an ESP32-S3 at 160 MHz with at least 4 MiB of flash. Its factory application partition is 3 MiB at `0x10000`; it reserves a 128 KiB read-only `ngram` data partition at `0x310000`. The model image has a 48-byte `NGPK` header with version 1, both payload sizes, and the model's SHA-256, followed by the NGTR v3 model and NGIX index. The image built with `enUS64.ngtr` is 112,907 bytes.

Older generic profiles used a 1 MiB factory application and placed `ngram` at `0x110000`. After upgrading that layout, rebuild and upload the matching partition table, application and n-gram image together. Project Creator upgrades only unchanged generated or exact stock legacy generic layouts, preserving the old files and SDK build state in its regeneration backup. Customized partition tables and existing FAT layouts require a manual merge. Minimal profiles and the 16 MiB CrowPanel presets retain their layouts.

`FlashPredictor` maps the model and index with `esp_partition_mmap`. The C++ reader uses the checkpoints to find node records without expanding the model. Autocorrect reads terminal counts directly from v3. Prefix ranking uses the exact nonleaf masses in the index. `DefaultPredictor()` exposes the mounted model through `Trie()`, folded prefix results through `SuggestFolded`, and UTF-8 word correction through `Autocorrect`. Pass the latest two committed words from the same sentence as context. Use one caller per predictor instance. [ESP-IDF flash mapping](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/spi_flash/index.html)

Autocorrect keeps only edit-distance cells that fit the insertion and deletion budget. With the 64-rune input cap, the table has at most 68 rows of eight doubles, or 4,352 bytes before traversal and UTF-8 path storage. Prefix and autocorrect scratch are allocated once per predictor. The port uses the desktop scorer's double-precision rules. [ESP-IDF floating-point behavior](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html)

### Build and measure

From an activated ESP-IDF PowerShell in the firmware directory, build with the compact model path and the generated GBUTest header described in the [keyboard parity tools](../tools/KeyboardParity/README.md). Supply `ESPOS_NGRAM_BENCH_CASES` when you want the boot-time benchmark.

```powershell
$build = Join-Path (Get-Location) 'build/ngram-s3'
$cases = Join-Path (Get-Location) 'build/keyboard-parity/reference.h'
idf.py -B $build -D "SDKCONFIG=$build/sdkconfig" -D SDKCONFIG_DEFAULTS=sdkconfig.ngram.defaults `
    -D IDF_TARGET=esp32s3 -D ESPOS_NGRAM_MODEL=D:/Corpus/enUS64.ngtr -D "ESPOS_NGRAM_BENCH_CASES=$cases" build
idf.py -B $build -p COMx flash monitor
```

Replace `COMx` with the board's serial port. The monitor reports GBUTest parity, startup and warmed p50/p95/p99/max lookup latency, scratch bytes and their memory region, free/largest/minimum heaps, and benchmark task stack headroom. The benchmark starts after Wi-Fi startup is requested. [ESP-IDF timer](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/esp_timer.html) · [ESP-IDF heap metrics](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/heap_debug.html)

To benchmark PSRAM scratch, use a separate build directory and append `sdkconfig.ngram-psram.defaults` to `SDKCONFIG_DEFAULTS` using the ESP-IDF list syntax `sdkconfig.ngram.defaults;sdkconfig.ngram-psram.defaults`. In `menuconfig`, select the RAM mode that matches the module (Quad or Octal), and check **ESPOS trie** → **Prefer PSRAM for trie query scratch**. The runtime reports the region it allocated and falls back to internal RAM when PSRAM is unavailable. [ESP-IDF external RAM](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/external-ram.html)

## Sentence boundaries

Training counts n-grams within each period-delimited segment of a line. Every literal `.` is a separator, including in abbreviations and decimal numbers. The period itself is absent from the trie.

At the start of input or when a period is typed, clear the previous words and start first-word prediction at node 1. Skip inter-sentence whitespace until the first word starts. Once the first word and its following space have been entered, traverse that word and `0x20` from node 0 to predict the next word. If unigrams were disabled, node 1 has zero mass and offers no first-word predictions.

## Weights

Every retained unigram, bigram, and trigram contributes its raw corpus count to the mass of each prefix on its path in the combined trie, including its root. The unigram-only trie uses the same calculation with counts from only the retained unigrams.

- The probability of the next byte at a node is `child.mass / node.mass`.
- The probability of ending the n-gram at that node is `(node.mass - sum(child.mass)) / node.mass`. The numerator is also the raw count for the exact n-gram. At a whole-word prefix, this is a model endpoint, which can occur within an input line.
- Given a prefix followed by a space, the probability of a particular next word is the mass of paths that reach that word and then either end or take another space, divided by the mass at the initial space node. This separates a whole word such as `cat` from a longer word such as `cats`.

When the root mass is zero, the corpus produced no retained n-grams and there are no probabilities to compute. Counts are stored as integers so a reader can rank transitions by mass and divide only when it needs a probability.

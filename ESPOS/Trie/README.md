# Trie models

This directory holds the supplied trie models and saved generator output.

| File | Size | Origin |
| --- | --- | --- |
| `enUS.ngtr` | 256 KiB | Existing English model |
| `enUS16.ngtr` | 16 KiB | Source model identified in the keyboard's [model provenance](../Keyboard/AdvancedKeyboard/models/PROVENANCE.md) |
| `esMX256-filtered.ngtr` | 256 KiB | Existing generator output, moved from `tools/NgramTrie` |

The keyboard's synchronized core includes its own versioned model assets under `Keyboard/AdvancedKeyboard`. New generation runs save models to the output path chosen in Corpus Workbench.

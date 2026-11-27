#!/usr/bin/env python3
"""Forward the trie partition CLI and imports to tools/python."""

from pathlib import Path

_source = Path(__file__).resolve().parent / "python" / "pack_ngram_partition.py"
__file__ = str(_source)
exec(compile(_source.read_bytes(), __file__, "exec"), globals())

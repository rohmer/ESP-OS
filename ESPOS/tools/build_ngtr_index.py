#!/usr/bin/env python3
"""Forward the trie index CLI and imports to tools/python."""

from pathlib import Path

_source = Path(__file__).resolve().parent / "python" / "build_ngtr_index.py"
__file__ = str(_source)
exec(compile(_source.read_bytes(), __file__, "exec"), globals())

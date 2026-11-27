#!/usr/bin/env python3
"""Forward the Python n-gram CLI and imports to tools/python."""

from pathlib import Path

_source = Path(__file__).resolve().parent / "python" / "ngram_model.py"
__file__ = str(_source)
exec(compile(_source.read_bytes(), __file__, "exec"), globals())

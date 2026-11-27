"""Forward the existing unittest entrypoint to tests/python."""

from pathlib import Path

_entrypoint = __file__
_source = Path(__file__).resolve().parents[1] / "tests" / "python" / "test_espos_config.py"
__file__ = str(_source)
try:
    exec(compile(_source.read_bytes(), __file__, "exec"), globals())
finally:
    __file__ = _entrypoint

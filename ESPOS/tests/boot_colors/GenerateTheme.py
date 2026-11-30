"""Generate the native render fixture with the production boot YAML pipeline."""

from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import espos_config
import yaml

source, output = map(Path, sys.argv[1:])
document = yaml.safe_load(source.read_text(encoding="utf-8"))
settings = espos_config.boot_screen_settings(document["boot_screen"], source.parent)
output.parent.mkdir(parents=True, exist_ok=True)
output.write_text(espos_config.boot_screen_header(settings), encoding="utf-8")

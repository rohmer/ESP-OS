"""Verify failed SDK shutdown cannot silently leave an ISR using a dead object."""
import subprocess
import sys

result = subprocess.run([sys.argv[1], "destructor_failure"], capture_output=True, timeout=15)
assert b"DESTRUCTOR_FAILURE_ARMED" in result.stdout, (result.returncode, result.stdout, result.stderr)
assert result.returncode in (-6, 3), (result.returncode, result.stdout, result.stderr)
print("Unquiesced destructor aborted as required")

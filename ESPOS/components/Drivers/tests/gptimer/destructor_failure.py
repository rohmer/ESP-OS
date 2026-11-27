"""Failed SDK shutdown must not return into an expired callback/context scope."""
import subprocess
import sys

result = subprocess.run([sys.argv[1], sys.argv[2]], capture_output=True, timeout=15)
assert b"GPTIMER_DESTRUCTOR_FAILURE_ARMED" in result.stdout, (
    result.returncode, result.stdout, result.stderr)
assert result.returncode in (-6, 3), (result.returncode, result.stdout, result.stderr)
print("Unreleased GPTimer destructor aborted as required:", sys.argv[2])

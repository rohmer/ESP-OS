"""Verify failed teardown cannot silently leave a dangling RMT ISR/payload."""
import subprocess
import sys

result = subprocess.run([sys.argv[1], sys.argv[2]], capture_output=True, timeout=15)
assert b"DESTRUCTOR_FAILURE_ARMED" in result.stdout, (result.returncode, result.stdout, result.stderr)
assert result.returncode in (-6, 3), (result.returncode, result.stdout, result.stderr)
print("Failed RMT shutdown aborted as required:", sys.argv[2])

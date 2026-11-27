import subprocess
import sys

completed = subprocess.run(sys.argv[1:], capture_output=True, text=True, timeout=10)
if completed.returncode == 0 or "DESTRUCTOR_FAILURE_READY" not in completed.stderr:
    raise SystemExit(f"Expected deliberate fail-fast destructor after marker, got {completed.returncode}: {completed.stderr}")

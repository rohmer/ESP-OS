"""Require an explicit expected call site and abort, not an arbitrary crash."""
import signal
import subprocess
import sys

completed = subprocess.run(sys.argv[1:], capture_output=True, timeout=10)
output = completed.stdout + completed.stderr
if b"ASPECT_EXPECTED_SELF_DESTRUCT_BEGIN" not in output or b"ASPECT_SELF_DESTRUCT_RETURNED" in output:
    raise AssertionError((completed.returncode, output))
if completed.returncode not in {3, -signal.SIGABRT, 0x40000015, -1073740791, 0xC0000409}:
    raise AssertionError((completed.returncode, output))
print("ASPECT_SELF_DESTRUCT_ABORT_VERIFIED")

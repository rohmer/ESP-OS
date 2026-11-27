"""Check fail-fast STL allocation when the library is built without exceptions."""
import signal
import subprocess
import sys
completed = subprocess.run(sys.argv[1:], capture_output=True, timeout=10)
output = completed.stdout + completed.stderr
if b"ASPECT_EXPECTED_OOM_BEGIN" not in output or b"ASPECT_OOM_RETURNED" in output:
    raise AssertionError((completed.returncode, output))
if completed.returncode not in {3, -signal.SIGABRT, 0x40000015, -1073740791, 0xC0000409}:
    raise AssertionError((completed.returncode, output))
print("ASPECT_NOEXCEPT_OOM_ABORT_VERIFIED", sys.argv[-1])

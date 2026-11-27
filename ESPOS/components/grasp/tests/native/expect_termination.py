"""Require the allocator to terminate rather than return invalid STL storage."""
import subprocess
import sys
import signal

completed = subprocess.run(sys.argv[1:], capture_output=True, timeout=10)
output = completed.stdout + completed.stderr
assert b"GRASP_EXPECTED_OOM_BEGIN" in output, (completed.returncode, output)
assert b"GRASP_OOM_RETURNED" not in output, output
expected = {3, -signal.SIGABRT, 0x40000015, -1073740791, 0xC0000409}
assert completed.returncode in expected, (completed.returncode, output)
print("Grasp no-exceptions allocation failure terminated as required:", sys.argv[-1])

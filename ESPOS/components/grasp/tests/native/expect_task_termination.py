"""Require self-reset to fail before its active FreeRTOS stack can be freed."""
import subprocess
import signal
import sys

completed = subprocess.run([sys.argv[1], "self-reset"], capture_output=True, timeout=10)
output = completed.stdout + completed.stderr
assert b"GRASP_EXPECTED_SELF_RESET_BEGIN" in output, (completed.returncode, output)
assert b"GRASP_SELF_RESET_RETURNED" not in output, output
expected_abort_codes = {3, -signal.SIGABRT, 0x40000015, -1073740791, 0xC0000409}
assert completed.returncode in expected_abort_codes, (completed.returncode, output)
print("Grasp task self-reset terminated before freeing active storage")

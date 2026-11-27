"""Cross-binutils regression for coexistence with ESP-IDF's crypto ABI."""
from pathlib import Path
import argparse
import subprocess
import sys
import tempfile
import unittest

TOOLS = None
COMPONENT = Path(__file__).resolve().parents[1]


class NamespaceTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="pkcs11-namespace-")
        self.root = Path(self.directory.name)
        self.addCleanup(self.directory.cleanup)

    def compile(self, name, code):
        source = self.root / (name + ".c")
        source.write_text(code, encoding="ascii")
        output = source.with_suffix(".o")
        subprocess.check_call([str(TOOLS / "xtensa-esp32s3-elf-gcc.exe"), "-ffreestanding", "-fno-lto", "-c", str(source), "-o", str(output)])
        return output

    def archive(self, *objects):
        archive = self.root / "private.a"
        subprocess.check_call([str(TOOLS / "xtensa-esp32s3-elf-ar.exe"), "rcs", str(archive), *map(str, objects)])
        return archive

    def rewrite(self, archive):
        return subprocess.run([sys.executable, str(COMPONENT / "namespace_crypto.py"),
                               "--nm", str(TOOLS / "xtensa-esp32s3-elf-nm.exe"),
                               "--objcopy", str(TOOLS / "xtensa-esp32s3-elf-objcopy.exe"),
                               "--archive", str(archive)], capture_output=True, text=True)

    def test_definitions_references_and_sdk_symbols_coexist(self):
        definition = self.compile("private", "int mbedtls_collision(void){return 11;} int psa_state=7; int C_GetFunctionList(void){return mbedtls_collision()+psa_state;}")
        reference = self.compile("reference", "extern int mbedtls_collision(void); extern int psa_state; int private_user(void){return mbedtls_collision()+psa_state;}")
        archive = self.archive(definition, reference)
        first = self.rewrite(archive)
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        second = self.rewrite(archive)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        sdk = self.compile("sdk", "int mbedtls_collision(void){return 31;} int psa_state=5;")
        linked = self.root / "combined.o"
        subprocess.check_call([str(TOOLS / "xtensa-esp32s3-elf-ld.exe"), "-r", "--whole-archive", str(archive), "--no-whole-archive", str(sdk), "-o", str(linked)])
        symbols = subprocess.check_output([str(TOOLS / "xtensa-esp32s3-elf-nm.exe"), str(linked)], text=True)
        for name in ("mbedtls_collision", "psa_state", "espos_pkcs11_private_mbedtls_collision", "espos_pkcs11_private_psa_state", "C_GetFunctionList", "private_user"):
            self.assertRegex(symbols, r"\b" + name + r"\b")

    def test_missing_private_crypto_dependency_cannot_bind_sdk(self):
        obj = self.compile("missing", "extern int mbedtls_missing(void); int C_GetFunctionList(void){return mbedtls_missing();}")
        result = self.rewrite(self.archive(obj))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("must not bind to SDK crypto", result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--tools", type=Path, required=True)
    args, rest = parser.parse_known_args()
    TOOLS = args.tools
    unittest.main(argv=[sys.argv[0], *rest])

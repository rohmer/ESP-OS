"""Compare production-provider results against independent Python hashlib/hmac."""
import hashlib
import hmac
from pathlib import Path
import random
import subprocess
import sys


def main():
    executable = Path(sys.argv[1])
    rng = random.Random(0x5641554C54)
    vectors = []
    for password in (b"", b"password", b"pass\0word", bytes(range(72)), b"a" * 63,
                     b"a" * 64, b"a" * 65, b"a" * 72, "Straße\u03c2\U0001f512".encode()):
        for iterations in (1, 2, 1000, 2000):
            salt = bytes(range(16))
            expected = hashlib.pbkdf2_hmac("sha256", password, salt, iterations, 32).hex()
            vectors.append(("pbkdf2", password, salt, iterations, expected))
    for _ in range(128):
        password = bytes(rng.randrange(256) for _ in range(rng.randrange(73)))
        salt = bytes(rng.randrange(256) for _ in range(rng.randrange(1, 65)))
        iterations = rng.choice((1, 2, 17, 1000, 2000, 4000))
        expected = hashlib.pbkdf2_hmac("sha256", password, salt, iterations, 32).hex()
        vectors.append(("pbkdf2", password, salt, iterations, expected))
    # RFC 4231 cases 1, 2 and 3; keys remain inside the public password bound.
    for key, data, expected in (
        (b"\x0b" * 20, b"Hi There", "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"),
        (b"Jefe", b"what do ya want for nothing?", "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"),
        (b"\xaa" * 20, b"\xdd" * 50, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"),
    ):
        if hmac.new(key, data, hashlib.sha256).hexdigest() != expected:
            raise AssertionError("RFC fixture mismatch")
        vectors.append(("hmac", key, data, 0, expected))
    for _ in range(64):
        key = bytes(rng.randrange(256) for _ in range(rng.randrange(73)))
        data = bytes(rng.randrange(256) for _ in range(rng.randrange(257)))
        vectors.append(("hmac", key, data, 0, hmac.new(key, data, hashlib.sha256).hexdigest()))
    # Exercise maximum public work factor once through a real provider.
    vectors.append(("pbkdf2", b"maximum-cost", bytes(range(16)), 4096000,
                    hashlib.pbkdf2_hmac("sha256", b"maximum-cost", bytes(range(16)), 4096000, 32).hex()))
    lines = [f"{mode} {key.hex() or '-'} {data.hex() or '-'} {iterations}"
             for mode, key, data, iterations, _ in vectors]
    process = subprocess.run([str(executable)], input="\n".join(lines) + "\n",
                             text=True, capture_output=True, timeout=60)
    if process.returncode:
        raise AssertionError((process.returncode, process.stdout, process.stderr))
    results = process.stdout.splitlines()
    if len(results) != len(vectors):
        raise AssertionError((len(results), len(vectors), process.stderr))
    for index, (actual, vector) in enumerate(zip(results, vectors)):
        if actual != vector[-1]:
            raise AssertionError(f"Vector {index} ({vector[0]}) differs: {actual} != {vector[-1]}")
    print(f"VAULT_DIFFERENTIAL_OK vectors={len(vectors)} provider_vs=Python_hashlib_hmac RFC4231=3 max_iterations=4096000")


if __name__ == "__main__":
    main()

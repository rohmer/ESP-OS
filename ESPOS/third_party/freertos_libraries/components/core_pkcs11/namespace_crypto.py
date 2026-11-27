#!/usr/bin/env python3
"""Isolate the upstream compatibility provider from ESP-IDF's crypto ABI.

The map is derived from actual external definitions, never guessed from C
syntax. objcopy rewrites those definitions and references in every archive
member together. libc, FreeRTOS, NVS and PKCS#11 symbols retain their names.
"""
import argparse
from pathlib import Path
import re
import subprocess

PREFIX = "espos_pkcs11_private_"

def crypto_symbols(nm, archive, defined=True):
    output = subprocess.check_output([nm, "--defined-only" if defined else "--undefined-only", "--extern-only", str(archive)], text=True)
    return sorted({line.split()[-1] for line in output.splitlines()
                   if line.split() and re.fullmatch(r"(?:mbedtls|psa)_[A-Za-z0-9_]+", line.split()[-1])})

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nm", required=True)
    parser.add_argument("--objcopy", required=True)
    parser.add_argument("--archive", required=True, type=Path)
    args = parser.parse_args()
    symbols = crypto_symbols(args.nm, args.archive)
    missing = set(crypto_symbols(args.nm, args.archive, defined=False)) - set(symbols)
    if missing:
        raise RuntimeError("Private provider must not bind to SDK crypto: " + ", ".join(sorted(missing)))
    if not symbols:
        print("corePKCS11 compatibility crypto already isolated")
        return
    mapping = args.archive.with_suffix(".crypto-symbols.txt")
    mapping.write_text("".join(f"{name} {PREFIX}{name}\n" for name in symbols), encoding="ascii")
    subprocess.check_call([args.objcopy, "--redefine-syms=" + str(mapping), str(args.archive)])
    remaining = crypto_symbols(args.nm, args.archive) + crypto_symbols(args.nm, args.archive, defined=False)
    if remaining:
        raise RuntimeError("Compatibility crypto symbols escaped: " + ", ".join(remaining))
    print(f"Isolated {len(symbols)} private corePKCS11 crypto symbols")

if __name__ == "__main__":
    main()

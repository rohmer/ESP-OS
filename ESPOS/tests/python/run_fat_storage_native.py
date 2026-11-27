"""Compile/run generated SDSPI ownership tests against explicit SDK fakes.

Run in a C++20 developer shell. This exercises generated firmware error paths;
real SDK ABI, filesystem and QEMU persistence checks live in Project Creator's
tests/fat_storage_sdk suite.
"""
import argparse
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))
import espos_config


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--ctest", default="ctest")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    build = (args.build_dir or root / "build" / "fat-storage-generated-native").resolve()
    document = {"espos": {"name": "storage-test", "profile": "minimal"},
                "libraries": {"fat_filesystem": True},
                "fat_filesystem": {"backend": "sdspi", "sdspi": {"host": 3, "clk": 4, "mosi": 5, "miso": 6, "cs": 7}}}
    espos_config.generate(espos_config.validate(document), build / "generated")
    subprocess.run([args.cmake, "-S", str(Path(__file__).parent / "fat_storage_native"),
                    "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_TRY_COMPILE_CONFIGURATION=Release",
                    "-DFAT_STORAGE_GENERATED_DIR=" + str(build / "generated" / "espos_fat_storage")], check=True)
    subprocess.run([args.cmake, "--build", str(build), "--parallel", "2"], check=True)
    subprocess.run([args.ctest, "--test-dir", str(build), "--output-on-failure",
                    "--output-junit", str(build / "results.xml")], check=True)


if __name__ == "__main__":
    main()

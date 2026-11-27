"""Build LwM2M tests with local tools and isolated loopback fixtures."""
import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ctest', default='ctest')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--sanitizers', action='store_true')
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64:
        parser.error('--jobs must be 1..64')
    tests = Path(__file__).resolve().parent
    build = (args.build_dir or tests.parents[2] / 'build/lwm2m-native').resolve()
    build.mkdir(parents=True, exist_ok=True)
    configure = [args.cmake, '-S', str(tests / 'native'), '-B', str(build), '-G', 'Ninja',
                 '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release',
                 '-DLWM2M_SANITIZERS=' + ('ON' if args.sanitizers else 'OFF')]
    subprocess.run(configure, check=True)
    subprocess.run([args.cmake, '--build', str(build), '--parallel', str(args.jobs)], check=True)
    subprocess.run([args.ctest, '--test-dir', str(build), '--output-on-failure',
                    '--output-junit', str(build/'results.xml')], check=True)


if __name__ == '__main__':
    main()

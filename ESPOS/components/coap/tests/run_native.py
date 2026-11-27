"""Build and run isolated CoAP tests; never install tools or packages."""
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
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('--aiocoap-path', type=Path)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64 or not 1 <= args.repeat <= 1000:
        parser.error('--jobs must be 1..64 and --repeat 1..1000')
    tests = Path(__file__).resolve().parent
    build = (args.build_dir or tests.parents[2] / 'build/coap-native').resolve()
    build.mkdir(parents=True, exist_ok=True)
    configure = [args.cmake, '-S', str(tests / 'native'), '-B', str(build), '-G', 'Ninja',
                    '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release',
                    '-DCOAP_SANITIZERS=' + ('ON' if args.sanitizers else 'OFF'),
                    '-DCOAP_AIOCOAP_TESTS=' + ('ON' if args.aiocoap_path else 'OFF')]
    if args.aiocoap_path:
        configure.append('-DCOAP_AIOCOAP_PATH=' + str(args.aiocoap_path.resolve()))
    subprocess.run(configure, check=True)
    subprocess.run([args.cmake, '--build', str(build), '--parallel', str(args.jobs)], check=True)
    command = [args.ctest, '--test-dir', str(build), '--output-on-failure',
               '--output-junit', str(build / 'results.xml')]
    if args.repeat > 1:
        command += ['--repeat', f'until-fail:{args.repeat}']
    subprocess.run(command, check=True)


if __name__ == '__main__':
    main()

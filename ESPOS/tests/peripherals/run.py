"""Build native ESP-IDF peripheral contracts and optionally run ESP32-S3 QEMU."""
import argparse
import importlib.util
import os
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import threading
import time


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target', choices=('esp32', 'esp32s3', 'esp32p4', 'esp32c2'), default='esp32s3')
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--qemu', action='store_true')
    parser.add_argument('--qemu-executable', type=Path)
    parser.add_argument('--analog-hardware', action='store_true', help='Opt in to real ADC/DAC setup; not for QEMU')
    parser.add_argument('--timeout', type=float, default=30)
    args = parser.parse_args()
    if args.jobs < 1 or args.timeout <= 0:
        parser.error('jobs and timeout must be positive')
    if args.qemu and (args.target != 'esp32s3' or args.analog_hardware):
        parser.error('QEMU contracts require esp32s3 without --analog-hardware')
    tests = Path(__file__).resolve().parent
    espos = tests.parents[1]
    project = tests / 'firmware'
    build = (args.build_dir or espos.parent / 'build' / ('peripherals-sdk-' + args.target)).resolve()
    build.mkdir(parents=True, exist_ok=True)
    if not args.no_build:
        idf = Path(os.environ['IDF_PATH']) / 'tools/idf.py'
        subprocess.run([sys.executable, str(idf), '-C', str(project), '-B', str(build),
            '-DIDF_TARGET=' + args.target, '-DSDKCONFIG=' + str(build / 'sdkconfig'),
            '-DSDKCONFIG_DEFAULTS=' + str(project / 'sdkconfig.defaults'),
            '-DPERIPHERALS_RUN_ANALOG_HARDWARE=' + ('ON' if args.analog_hardware else 'OFF'),
            '-DPERIPHERALS_QEMU_TIMER_ONLY=' + ('ON' if args.qemu else 'OFF'),
            'reconfigure'], check=True)
        subprocess.run(['cmake', '--build', str(build), '--parallel', str(args.jobs)], check=True)
    if not args.qemu:
        print('PERIPHERAL_BUILD_VERIFIED target=' + args.target)
        return
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    if 'PERIPHERALS_QEMU_TIMER_ONLY:BOOL=ON' not in cache:
        parser.error('Rebuild with --qemu (without --no-build) to omit hardware ADC startup calibration')
    spec = importlib.util.spec_from_file_location('espos_peripheral_qemu', espos / 'tools/qemu/run.py')
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    flash, efuse = runner.make_flash(build, build, False)
    bundled = espos / 'tools/qemu/windows-x64/qemu'
    qemu = args.qemu_executable or (bundled / 'bin/qemu-system-xtensa.exe' if os.name == 'nt'
                                    else Path(shutil.which('qemu-system-xtensa') or 'qemu-system-xtensa'))
    command = [str(qemu)]
    if os.name == 'nt' and qemu.resolve() == (bundled / 'bin/qemu-system-xtensa.exe').resolve():
        command += ['-L', str(bundled / 'share/qemu')]
    command += ['-M', 'esp32s3', '-m', '32M', '-drive', f'file={flash},if=mtd,format=raw',
        '-drive', f'file={efuse},if=none,format=raw,id=efuse',
        '-global', 'driver=nvram.esp32s3.efuse,property=drive,value=efuse',
        '-global', 'driver=timer.esp32s3.timg,property=wdt_disable,value=true',
        '-nic', 'none', '-display', 'none', '-monitor', 'none', '-serial', 'stdio']
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
    received = queue.Queue()
    lines = []

    def read_output():
        for line in iter(process.stdout.readline, b''):
            received.put(line)
        received.put(None)

    reader = threading.Thread(target=read_output, daemon=True)
    reader.start()
    complete = False
    deadline = time.monotonic() + args.timeout
    try:
        while time.monotonic() < deadline:
            try:
                line = received.get(timeout=0.2)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            if b'PERIPHERAL_DONE' in line:
                complete = True
                break
            if any(marker in line for marker in (b'PERIPHERAL_FAILED', b'assert failed', b'Guru Meditation')):
                break
    finally:
        runner.stop_process(process)
        reader.join(timeout=2)
        while not received.empty():
            line = received.get_nowait()
            if line is not None:
                lines.append(line)
        process.stdout.close()
    output = b''.join(lines)
    (build / 'qemu.log').write_bytes(output)
    text = output.decode('utf-8', errors='replace')
    for line in text.splitlines():
        if 'PERIPHERAL_' in line:
            print(line)
    if not complete or 'PERIPHERAL_GPTIMER_OK irq=1' not in text or 'PERIPHERAL_DIGITAL_VALIDATION_OK' not in text:
        raise RuntimeError(text[-12000:])
    print('PERIPHERAL_QEMU_VERIFIED owned_process_stopped=' + str(process.poll() is not None))


if __name__ == '__main__':
    run()

"""Build actual ESP-IDF FatFs tests; run only owned emulator flash images."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def region(path,offset,size):
    with path.open('rb') as stream:stream.seek(offset);data=stream.read(size)
    assert len(data)==size
    return data
def emulate(runner,project,build,flash,efuse,qemu,timeout,phase):
    runtime=qemu.parent.parent
    command=[str(qemu),'-L',str(runtime/'share/qemu'),'-M','esp32s3','-m','32M',
             '-drive',f'file={flash},if=mtd,format=raw','-drive',f'file={efuse},if=none,format=raw,id=efuse',
             '-global','driver=nvram.esp32s3.efuse,property=drive,value=efuse',
             '-global','driver=timer.esp32s3.timg,property=wdt_disable,value=true',
             '-nic','none','-display','none','-monitor','none','-serial','stdio']
    process=subprocess.Popen(command,cwd=project,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
    received=queue.Queue();lines=[]
    def read():
        for line in iter(process.stdout.readline,b''):received.put(line)
        received.put(None)
    reader=threading.Thread(target=read,daemon=True);reader.start();completed=False
    deadline=time.monotonic()+timeout
    try:
        while time.monotonic()<deadline:
            try:line=received.get(timeout=.2)
            except queue.Empty:continue
            if line is None:break
            lines.append(line)
            if b'FAT_FILESYSTEM_FIRMWARE_DONE' in line:completed=True;break
            if any(marker in line for marker in (b'FAT_FILESYSTEM_FIRMWARE_FAILED',b'assert failed',b'Guru Meditation',b'abort() was called')):break
    finally:
        runner.stop_process(process);reader.join(timeout=2)
        while not received.empty():
            line=received.get_nowait()
            if line is not None:lines.append(line)
        process.stdout.close()
    output=b''.join(lines).decode('utf-8',errors='replace')
    (build/f'qemu-{phase}.log').write_text(output,encoding='utf-8')
    for line in output.splitlines():
        if 'FAT_FILESYSTEM_' in line:print(line)
    required='FAT_FILESYSTEM_SDK_OK' if phase=='fresh' else 'FAT_FILESYSTEM_REBOOT_RESTORE_OK'
    if not completed or required not in output or 'FAT_FILESYSTEM_FIRMWARE_FAILED' in output:raise RuntimeError(output[-12000:])
    assert process.poll() is not None
    return output

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target',choices=('esp32s3','esp32p4'),default='esp32s3')
    parser.add_argument('--build-dir',type=Path);parser.add_argument('--build-only',action='store_true')
    parser.add_argument('--timeout',type=float,default=60);parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--qemu',type=Path)
    args=parser.parse_args()
    if not 1<=args.jobs<=64 or not 0<args.timeout<=3600:parser.error('invalid jobs or timeout')
    if args.target!='esp32s3' and not args.build_only:parser.error('use --build-only for ESP32-P4')
    tests=Path(__file__).resolve().parent;project=tests/'firmware';firmware=tests.parents[2]
    build=(args.build_dir or firmware/'build'/('fat-filesystem-'+args.target)).resolve();build.mkdir(parents=True,exist_ok=True)
    idf=Path(os.environ['IDF_PATH'])/'tools/idf.py'
    subprocess.run([sys.executable,str(idf),'-C',str(project),'-B',str(build),f'-DIDF_TARGET={args.target}',
                    f'-DSDKCONFIG={build/"sdkconfig"}',f'-DSDKCONFIG_DEFAULTS={project/"sdkconfig.defaults"}','reconfigure'],check=True)
    subprocess.run(['cmake','--build',str(build),'--parallel',str(args.jobs)],check=True)
    sources=[tests.parent/'CMakeLists.txt',*sorted((tests.parent/'include').rglob('*.h')),*sorted((tests.parent/'src').glob('*.cpp')),
             project/'main/main.cpp',project/'partitions.csv',project/'sdkconfig.defaults']
    proof={'date':'2026-11-26','sdk':'ESP-IDF 6.1','target':args.target,'image_bytes':(build/'fat_filesystem_contract.bin').stat().st_size,
           'production_and_fixture_sha256':{path.relative_to(firmware).as_posix():sha(path) for path in sources},
           'physical_flash_performed':False,'sd_card_access_performed':False,'sdk_fatfs_used':True}
    if args.build_only:
        proof['validation']='SDK full firmware build only';(build/'validation.json').write_text(json.dumps(proof,indent=2)+'\n')
        print(f'FAT_FILESYSTEM_BUILD_VERIFIED target={args.target}');return
    runner_path=firmware/'tools/qemu/run.py';spec=importlib.util.spec_from_file_location('espos_fat_qemu',runner_path)
    runner=importlib.util.module_from_spec(spec);spec.loader.exec_module(runner)
    # Both inputs and merged outputs stay within this standalone owned build.
    flash,efuse=runner.make_flash(build,build,False)
    nvs_before=hashlib.sha256(region(flash,0x9000,0x6000)).hexdigest()
    ro_before=hashlib.sha256(region(flash,0x1f0000,0x10000)).hexdigest()
    assert ro_before==sha(build/'fat_ro.bin')
    rw_before=region(flash,0x190000,0x60000);assert rw_before==b'\xff'*len(rw_before)
    qemu=(args.qemu or firmware/'tools/qemu/windows-x64/qemu/bin/qemu-system-xtensa.exe').resolve()
    if not qemu.is_file():raise FileNotFoundError(qemu)
    fresh=emulate(runner,project,build,flash,efuse,qemu,args.timeout,'fresh')
    ro_after_first=hashlib.sha256(region(flash,0x1f0000,0x10000)).hexdigest();assert ro_after_first==ro_before
    rw_after=hashlib.sha256(region(flash,0x190000,0x60000)).hexdigest()
    assert rw_after!=hashlib.sha256(rw_before).hexdigest()
    reboot=emulate(runner,project,build,flash,efuse,qemu,args.timeout,'reboot')
    ro_after_second=hashlib.sha256(region(flash,0x1f0000,0x10000)).hexdigest();assert ro_after_second==ro_before
    nvs_after=hashlib.sha256(region(flash,0x9000,0x6000)).hexdigest();assert nvs_after==nvs_before
    proof.update(validation='Actual SDK FatFs/VFS in owned ESP32-S3 QEMU flash, including power-cycle persistence',
                 owned_qemu_processes_stopped=True,ro_partition_sha256_before=ro_before,
                 ro_partition_sha256_after=ro_after_second,ro_partition_unchanged=True,
                 non_fat_nvs_partition_unchanged=True,nvs_partition_sha256_before=nvs_before,nvs_partition_sha256_after=nvs_after,
                 rw_partition_initialized_from_blank=True,rw_partition_sha256_after=rw_after,
                 first_boot_markers=[line for line in fresh.splitlines() if 'FAT_FILESYSTEM_' in line],
                 reboot_markers=[line for line in reboot.splitlines() if 'FAT_FILESYSTEM_' in line])
    (build/'validation.json').write_text(json.dumps(proof,indent=2)+'\n')
    print('FAT_FILESYSTEM_QEMU_VERIFIED native_sdk_fatfs=1 reboot_persistence=1 raw_ro_unchanged=1 owned_processes_stopped=1')
if __name__=='__main__':main()

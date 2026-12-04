#!/usr/bin/env python3
"""Build libHanoipStubs.a (kits/hanoip/HanoipStubs.c) with the compile flags of this kernel's own startup.o,
as sheng's build-boot-progress.py does, so the object matches the kernel's ABI (arm64e, -mkernel)."""
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/hanoip-stubs'
OUT.mkdir(parents=True, exist_ok=True)
record = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/startup.o.json')
                    .read_text().strip().rstrip(','))
source = ROOT / 'kits/hanoip/HanoipStubs.c'
obj = OUT / 'HanoipStubs.o'
command, args, i = [], record['arguments'], 0
while i < len(args):
    arg = args[i]
    if arg == record['file']:
        command.append(str(source))
    elif arg in ('-o', '-MF', '-MT', '-MJ'):
        if arg == '-o':
            command += ['-o', str(obj)]
        i += 1
    elif arg == '-Xclang' and args[i + 1].startswith('-W'):
        i += 1
    elif not arg.startswith('-W'):
        command.append(arg)
    i += 1
command += ['-mgeneral-regs-only', '-Wall', '-Wextra', '-Werror']
subprocess.run(command, cwd=record['directory'], check=True, timeout=90)
archive = OUT / 'libHanoipStubs.a'
archive.unlink(missing_ok=True)
subprocess.run(['xcrun', 'ar', 'rcs', str(archive), str(obj)], check=True, timeout=30)
print(f'hanoip stubs: {archive}')

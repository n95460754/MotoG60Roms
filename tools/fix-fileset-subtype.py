#!/usr/bin/env python3
"""Make the com.apple.kernel entry of an MH_FILESET kernelcache carry the collection's cpusubtype.

DarwinBoot (ParseKernel) refuses a kernelcache whose com.apple.kernel header has another cpusubtype than the
fileset header (EFI_LOAD_ERROR). XNU built with open-source clang on Linux gets 0x80000002 (arm64e, ptrauth ABI)
while the prelinked collection is 0xC0000002 (with the kernel-ABI bit 0x40000000 that Apple's clang sets for
-mkernel). Measured on hanoip: DarwinBoot "Load Error" at its ParseKernel check (test F, Dec 2026).

The rewrite changes only that 32-bit field, in place. Usage: fix-fileset-subtype.py KERNEL [-o OUT]
"""
import argparse
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
MH_FILESET = 12
LC_FILESET_ENTRY = 0x80000035


def fix(data):
    if struct.unpack_from('<I', data, 0)[0] != MH_MAGIC_64 or struct.unpack_from('<I', data, 12)[0] != MH_FILESET:
        raise SystemExit('not a 64-bit MH_FILESET kernelcache')
    top = struct.unpack_from('<I', data, 8)[0]
    ncmds, sizeofcmds = struct.unpack_from('<II', data, 16)
    offset, end = 32, 32 + sizeofcmds
    for _ in range(ncmds):
        cmd, length = struct.unpack_from('<II', data, offset)
        if length < 8 or offset + length > end:
            raise SystemExit('malformed load commands')
        if cmd == LC_FILESET_ENTRY:
            name_offset = struct.unpack_from('<I', data, offset + 24)[0]
            name = bytes(data[offset + name_offset:offset + length]).split(b'\0')[0]
            if name == b'com.apple.kernel':
                header = struct.unpack_from('<Q', data, offset + 16)[0]
                if struct.unpack_from('<I', data, header)[0] != MH_MAGIC_64:
                    raise SystemExit('com.apple.kernel header not found at its file offset')
                old = struct.unpack_from('<I', data, header + 8)[0]
                if (old & 0x00FFFFFF) != (top & 0x00FFFFFF):
                    raise SystemExit(f'kernel cpusubtype {old:#x} differs from the fileset {top:#x} beyond ABI flags')
                struct.pack_into('<I', data, header + 8, top)
                return old, top
        offset += length
    raise SystemExit('no com.apple.kernel entry')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('kernel')
    parser.add_argument('-o', '--output')
    args = parser.parse_args()
    data = bytearray(open(args.kernel, 'rb').read())
    old, new = fix(data)
    with open(args.output or args.kernel, 'wb') as handle:
        handle.write(data)
    print(f'com.apple.kernel cpusubtype {old:#010x} -> {new:#010x}', file=sys.stderr)


if __name__ == '__main__':
    main()

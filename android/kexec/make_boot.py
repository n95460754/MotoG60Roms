#!/usr/bin/env python3
"""
A boot image (header version 3) with its kernel exchanged; ramdisk and everything else stay. Writes a file, nothing else.

usage: make_boot.py BOOT.img Image.gz OUT.img
"""
import gzip, re, struct, sys

PAGE, PARTITION = 4096, 64 << 20


def pad(b):
    return b + bytes(-len(b) % PAGE)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.strip())
    old, kernel = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read()
    size, ramdisk = struct.unpack_from('<2I', old, 8)
    if old[:8] != b'ANDROID!' or struct.unpack_from('<I', old, 40)[0] != 3:
        sys.exit('make_boot: not a boot image with header version 3')
    at = PAGE + len(pad(bytes(size)))
    if at + ramdisk > len(old):
        sys.exit('make_boot: the boot image is cut off')
    name = lambda b: re.search(rb'Linux version \d\S*', b).group()
    new, had = gzip.decompress(kernel), gzip.decompress(old[PAGE:PAGE + size])
    if new[56:60] != b'ARMd':
        sys.exit('make_boot: not a gzip of an arm64 kernel')
    # the modules on the vendor partition are only taken by a kernel of the same name
    if name(new) != name(had):
        sys.exit(f'make_boot: {name(new).decode()} is not {name(had).decode()}')
    out = pad(old[:8] + struct.pack('<I', len(kernel)) + old[12:PAGE]) + pad(kernel) + pad(old[at:at + ramdisk])
    if len(out) > PARTITION:
        sys.exit('make_boot: too big for the boot partition')
    open(sys.argv[3], 'wb').write(out)
    print(f'{sys.argv[3]}: {name(new).decode()}, kernel {len(kernel)} bytes, ramdisk {ramdisk} bytes')


if __name__ == '__main__':
    main()

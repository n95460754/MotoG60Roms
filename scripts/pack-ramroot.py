#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack a macOS root disk image for the RAM-only Moto G60 boot and check that it fits.

Input: a raw disk image of the root (APFS container holding the BaseSystem volume), as produced by
macOS-ForSheng's root preparation scripts, but never written to the phone's flash.

Output: the same zero-page sparse format as the Pixel 8a port's kernel ("AKSPRS01": header, page
bitmap, non-zero 4 KiB pages; see platform-akita/sparse-kernel.py upstream), so DarwinBoot's existing
ExpandSparseKernel() expands it, here into the RAM-disk window handed to NativeRamBlock.

The two limits that decide everything on a RAM-only phone:

  --download-limit  what `fastboot boot` accepts at once (`fastboot getvar max-download-size`;
                    scripts/check-hanoip.sh prints it). The boot image = UEFI + kernelcache + this file.
  --ram             the largest free RAM run (tools/dtb-to-memorymap.py prints it). It must hold the
                    EXPANDED root, XNU, and leave the system enough RAM to work: there is no swap.

  pack-ramroot.py root.img -o root.sparse --download-limit 0x20000000 --ram 0x140000000
"""
import argparse
import struct
import sys

PAGE = 4096
MAGIC = b'AKSPRS01'
HEADER = struct.Struct('<8sQII8x')   # magic, expanded size, page size, page count, reserved

MIB = 1 << 20
# Rough fixed costs, refined once the first boot logs real numbers (see docs/ram-only-boot.md).
KERNEL_AND_KEXTS = 160 * MIB
UEFI_FD_AND_BOOT = 64 * MIB
MIN_WORKING_RAM = 2048 * MIB      # WindowServer + launchd + Finder/Recovery apps without swap


def sparse_stream(src, dst):
    """Two passes over the input so that a multi-GiB image never has to fit in the host's RAM."""
    src.seek(0, 2)
    size = src.tell()
    pages = (size + PAGE - 1) // PAGE
    bitmap = bytearray((pages + 7) // 8)
    src.seek(0)
    for index in range(pages):
        if any(src.read(PAGE)):
            bitmap[index // 8] |= 1 << (index % 8)
    dst.write(HEADER.pack(MAGIC, size, PAGE, pages))
    dst.write(bitmap)
    src.seek(0)
    stored = 0
    for index in range(pages):
        page = src.read(PAGE)
        if bitmap[index // 8] >> (index % 8) & 1:
            dst.write(page)
            stored += 1
    return size, pages, stored


def expand(blob):
    """Reference expander (same algorithm as DarwinBoot's)."""
    magic, size, page, pages = struct.unpack_from('<8sQII', blob)
    if magic != MAGIC or page != PAGE:
        raise ValueError('not an AKSPRS01 image')
    out = bytearray(size)
    head = HEADER.size + (pages + 7) // 8
    cursor = head
    for index in range(pages):
        if blob[HEADER.size + index // 8] >> (index % 8) & 1:
            length = min(PAGE, size - index * PAGE)
            out[index * PAGE:index * PAGE + length] = blob[cursor:cursor + length]
            cursor += length
    if cursor != len(blob):
        raise ValueError('trailing or missing bytes')
    return bytes(out)


def budget(expanded, packed, download_limit, ram):
    ok = True
    lines = [f'root expanded {expanded / MIB:9.1f} MiB   packed {packed / MIB:9.1f} MiB']
    if download_limit:
        need = packed + UEFI_FD_AND_BOOT + KERNEL_AND_KEXTS
        good = need <= download_limit
        ok &= good
        lines.append(f'fastboot boot image ~{need / MIB:9.1f} MiB  of {download_limit / MIB:.1f} MiB allowed'
                     f'  {"OK" if good else "TOO BIG: prune the root or use the two-stage USB loader"}')
    if ram:
        left = ram - expanded - KERNEL_AND_KEXTS
        good = left >= MIN_WORKING_RAM
        ok &= good
        lines.append(f'RAM left for macOS to run ~{left / MIB:9.1f} MiB (want >= {MIN_WORKING_RAM / MIB:.0f})'
                     f'  {"OK" if good else "TOO LITTLE: prune the root"}')
    return ok, lines


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('root')
    ap.add_argument('-o', '--output', required=True)
    ap.add_argument('--download-limit', type=lambda v: int(v, 0), default=0)
    ap.add_argument('--ram', type=lambda v: int(v, 0), default=0)
    args = ap.parse_args(argv)
    with open(args.root, 'rb') as src, open(args.output, 'wb') as dst:
        size, pages, stored = sparse_stream(src, dst)
        packed = dst.tell()
    print(f'{args.output}: {pages} pages, {stored} stored ({100 * stored / max(pages, 1):.1f}%)')
    ok, lines = budget(size, packed, args.download_limit, args.ram)
    print('\n'.join(lines))
    return 0 if ok else 2


if __name__ == '__main__':
    sys.exit(main())

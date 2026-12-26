#!/usr/bin/env python3
"""
HakiOS's U-Boot as an Android boot image, header version 3, for `fastboot boot` on the Moto G60. Writes a file, nothing else.

  kernel  = gzip(u-boot.bin): the bootloader adds the phone's own device tree, from its vendor_boot and dtbo partitions
  ramdisk = an "HKUB" container with loader.efi and an XNUP payload; or a placeholder, and U-Boot waits for the host

usage: mkbootimg_v3.py -u u-boot.bin [-l loader.efi [-p payload.bin]] -o out.img [-c out.hkub]
"""
import argparse, gzip, struct, sys, zlib

PAGE, HEADER_SIZE, PARTITION = 4096, 1580, 64 << 20
PAYLOAD_MAX = 0x04000000 - 0x100000


def container(entries):
    header_size = 16 + 32 * len(entries)
    start = (header_size + 0xfff) & ~0xfff
    table, body = b'', b''
    for name, data in entries:
        table += struct.pack('<16sIIII', name.encode(), start + len(body), len(data), zlib.crc32(data), 0)
        body += data + bytes(-len(data) % 0x1000)
    head = struct.pack('<4sIII', b'HKUB', 1, len(entries), header_size) + table
    return head + bytes(start - len(head)) + body


def boot_image(kernel, ramdisk, cmdline=b''):
    head = struct.pack('<8sIIII4II1536s', b'ANDROID!', len(kernel), len(ramdisk), 0, HEADER_SIZE, 0, 0, 0, 0, 3, cmdline)
    assert len(head) == HEADER_SIZE
    pad = lambda b: b + bytes(-len(b) % PAGE)
    return pad(head) + pad(kernel) + pad(ramdisk)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('-u', '--u-boot', required=True)
    ap.add_argument('-l', '--loader')
    ap.add_argument('-p', '--payload')
    ap.add_argument('-o', '--output', required=True)
    ap.add_argument('-c', '--container', help='also write the container alone, for fastboot stage')
    a = ap.parse_args()
    if a.payload and not a.loader:
        sys.exit('mkbootimg_v3: a payload needs a loader (-l)')
    u_boot = open(a.u_boot, 'rb').read()
    if u_boot[0x38:0x3c] != b'ARM\x64':
        sys.exit('mkbootimg_v3: u-boot.bin has no arm64 Linux image header: ABL would not start it')
    entries = []
    if a.payload:
        data = open(a.payload, 'rb').read()
        if data[:4] != b'XNUP' or len(data) > PAYLOAD_MAX:
            sys.exit(f'mkbootimg_v3: not an XNUP payload, or over {PAYLOAD_MAX} bytes')
        entries.append(('payload', data))
    if a.loader:
        data = open(a.loader, 'rb').read()
        if data[:2] != b'MZ':
            sys.exit('mkbootimg_v3: the loader is not a UEFI application')
        entries.append(('loader', data))
    hkub = container(entries) if entries else b''
    if a.container:
        open(a.container, 'wb').write(hkub)
    image = boot_image(gzip.compress(u_boot, 9, mtime=0), hkub or bytes(16))
    open(a.output, 'wb').write(image)
    note = '' if len(image) <= PARTITION else '; larger than the 64 MiB boot partition: `fastboot boot` may refuse it'
    print(f'{a.output}: {len(image)} bytes ({", ".join(n for n, _ in entries) or "U-Boot alone"}){note}')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Build kali-boot.img: PixelOS's own hanoip kernel + a small ramdisk that runs Kali from the SD card.

    build.py --boot PIXELOS_BOOT_IMG --busybox BUSYBOX_ARM64_STATIC -o kali-boot.img

PIXELOS_BOOT_IMG must be the boot.img of the PixelOS build installed on the phone (boot header v3): with
`fastboot boot` the bootloader takes the dtb, the vendor ramdisk and the kernel command line from the phone's
own vendor_boot partition, which belongs to that build. tools/ota-extract-remote.py can take boot.img out of the
build's OTA zip without downloading the whole zip.

The image is for `fastboot boot` only (RAM); nothing is flashed.
"""
import argparse
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
PAGE = 4096


def cpio_newc(entries):
    """entries: (path, mode, data bytes or None, rdev (major, minor) or None). Returns the archive bytes."""
    out = bytearray()
    ino = 1
    for path, mode, data, rdev in entries + [('TRAILER!!!', 0, b'', None)]:
        name = path.encode() + b'\0'
        body = data or b''
        major, minor = rdev or (0, 0)
        fields = [ino, mode, 0, 0, 1, 0, len(body), 0, 0, major, minor, len(name), 0]
        out += b'070701' + b''.join(b'%08X' % f for f in fields) + name
        out += bytes(-len(out) % 4)
        out += body
        out += bytes(-len(out) % 4)
        ino += 1
    return bytes(out)


def ramdisk(busybox):
    dirs = ['kali', 'bin', 'sbin', 'dev', 'proc', 'sys', 'run', 'tmp', 'mnt', 'mnt/kali', 'etc', 'root']
    entries = [(d, 0o040755, None, None) for d in dirs]
    entries += [
        ('dev/console', 0o020600, None, (5, 1)),
        ('dev/null', 0o020666, None, (1, 3)),
        ('dev/kmsg', 0o020644, None, (1, 11)),
        ('init', 0o100755, (HERE / 'init').read_bytes(), None),
        ('kali/busybox', 0o100755, Path(busybox).read_bytes(), None),
        ('kali/kali-shell', 0o100755, (HERE / 'kali-shell').read_bytes(), None),
        ('kali/sd-usb', 0o100755, (HERE / 'sd-usb').read_bytes(), None),
        ('kali/kali-desktop', 0o100755, (HERE / 'kali-desktop').read_bytes(), None),
        ('etc/passwd', 0o100644, b'root:x:0:0:root:/root:/bin/sh\n', None),
        ('etc/group', 0o100644, b'root:x:0:\ntty:x:5:\n', None),
    ]
    return lz4_legacy(cpio_newc(entries))


def lz4_legacy(data, chunk=8 << 20):
    """LZ4 legacy frame (magic 0x184C2102, then [le32 size][block] per 8 MiB), the format of PixelOS's ramdisks.

    With boot header v3 the bootloader puts the phone's vendor ramdisk (LZ4 legacy) right before this one. The
    kernel's LZ4 reader takes whatever follows as more LZ4 blocks: a gzip ramdisk there failed with "Decoding
    failed" (seen in console-ramoops on the phone), so this ramdisk has to be LZ4 legacy too.
    """
    import lz4.block
    out = bytearray(struct.pack('<I', 0x184C2102))
    for pos in range(0, len(data), chunk):
        block = lz4.block.compress(data[pos:pos + chunk], mode='high_compression', store_size=False)
        out += struct.pack('<I', len(block)) + block
    return bytes(out)


def boot_v3(kernel, ramdisk_bytes, os_version, cmdline=b''):
    header = struct.pack('<8sIIII4II', b'ANDROID!', len(kernel), len(ramdisk_bytes), os_version, 1580, 0, 0, 0, 0, 3)
    header += cmdline.ljust(1536, b'\0')
    out = bytearray(header.ljust(PAGE, b'\0'))
    for blob in (kernel, ramdisk_bytes):
        out += blob
        out += bytes(-len(out) % PAGE)
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--boot', required=True, help="PixelOS boot.img (the build installed on the phone)")
    parser.add_argument('--busybox', required=True, help='static arm64 busybox')
    parser.add_argument('-o', '--output', required=True)
    args = parser.parse_args()
    boot = Path(args.boot).read_bytes()
    if boot[:8] != b'ANDROID!' or struct.unpack_from('<I', boot, 40)[0] != 3:
        raise SystemExit('expected an Android boot image with header version 3 (PixelOS for hanoip)')
    kernel_size, _, os_version = struct.unpack_from('<III', boot, 8)
    kernel = boot[PAGE:PAGE + kernel_size]
    image = boot_v3(kernel, ramdisk(args.busybox), os_version, b'printk.devkmsg=on')
    Path(args.output).write_bytes(image)
    print(f'{args.output}: {len(image)} bytes (kernel {kernel_size}, os_version {os_version:#x})')


if __name__ == '__main__':
    main()

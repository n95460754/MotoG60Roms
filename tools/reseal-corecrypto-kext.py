#!/usr/bin/env python3
"""Re-seal Apple's corecrypto kext inside a kernel collection after its code was rewritten (pacfix).

corecrypto's FIPS power-on self test (fipspost_post_integrity) computes HMAC-SHA256, key = one zero byte, over
the first __text section of a __TEXT/__TEXT_EXEC segment of its own Mach-O, and compares it with the 32 bytes in
its __TEXT,__fips_hmacs section. pacfix has to rewrite PAC instructions in that __text, so the stored value no
longer matches and XNU panics "FIPS Kernel POST Failed (-2074)" (test 2 = integrity, -74 = CCPOST_INTEGRITY_ERROR;
seen on hanoip, Dec 2026). This writes the HMAC of the code as it is now. No self test is disabled: the
known-answer tests still run, and the integrity test still checks the code that actually runs.

Usage: reseal-corecrypto-kext.py KERNEL [--bundle com.apple.kec.corecrypto] [--check]
  --check: only report whether the stored value matches (exit 1 if not).
"""
import argparse
import hashlib
import hmac
import struct
import sys

LC_SEGMENT_64 = 0x19
LC_FILESET_ENTRY = 0x80000035


def entry_header(data, bundle):
    ncmds = struct.unpack_from('<I', data, 16)[0]
    offset = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', data, offset)
        if cmd == LC_FILESET_ENTRY:
            name_off = struct.unpack_from('<I', data, offset + 24)[0]
            name = bytes(data[offset + name_off:offset + size]).split(b'\0')[0].decode()
            if name == bundle:
                return struct.unpack_from('<Q', data, offset + 16)[0]
        offset += size
    raise SystemExit(f'no fileset entry {bundle}')


def sections(data, header):
    """(segname, sectname, fileoff, size) in load-command order; fileset entry offsets are file-absolute."""
    ncmds = struct.unpack_from('<I', data, header + 16)[0]
    offset = header + 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', data, offset)
        if cmd == LC_SEGMENT_64:
            segname = bytes(data[offset + 8:offset + 24]).rstrip(b'\0').decode()
            nsects = struct.unpack_from('<I', data, offset + 64)[0]
            for i in range(nsects):
                s = offset + 72 + i * 80
                sectname = bytes(data[s:s + 16]).rstrip(b'\0').decode()
                sect_seg = bytes(data[s + 16:s + 32]).rstrip(b'\0').decode()
                _, sect_size, fileoff = struct.unpack_from('<QQI', data, s + 32)
                yield segname, sect_seg, sectname, fileoff, sect_size
        offset += size


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('kernel')
    parser.add_argument('--bundle', default='com.apple.kec.corecrypto')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    data = bytearray(open(args.kernel, 'rb').read())
    header = entry_header(data, args.bundle)
    text = stored = None
    for segname, sect_seg, sectname, fileoff, size in sections(data, header):
        # fipspost_get_hmac: segments whose name starts with __TEXT; first section __text of segment __TEXT/__TEXT_EXEC.
        if text is None and segname.startswith('__TEXT') and sectname == '__text' and sect_seg in ('__TEXT', '__TEXT_EXEC'):
            text = (fileoff, size)
        if sectname == '__fips_hmacs' and sect_seg == '__TEXT':
            stored = (fileoff, size)
    if text is None or stored is None or stored[1] != 32:
        raise SystemExit(f'{args.bundle}: __text or a 32-byte __TEXT,__fips_hmacs not found')
    digest = hmac.new(b'\0', bytes(data[text[0]:text[0] + text[1]]), hashlib.sha256).digest()
    current = bytes(data[stored[0]:stored[0] + 32])
    print(f'{args.bundle}: __text {text[1]:#x} bytes, stored {current.hex()[:16]}..., computed {digest.hex()[:16]}...',
          file=sys.stderr)
    if args.check:
        sys.exit(0 if digest == current else 1)
    data[stored[0]:stored[0] + 32] = digest
    with open(args.kernel, 'wb') as handle:
        handle.write(data)
    print(f'{args.bundle}: {"unchanged" if digest == current else "resealed"}', file=sys.stderr)


if __name__ == '__main__':
    main()

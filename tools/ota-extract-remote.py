#!/usr/bin/env python3
"""Extract single partitions (boot, vendor_boot, dtbo...) from an Android OTA zip on a web server, without
downloading the whole zip: HTTP range requests for the zip directory, the payload.bin manifest and the data
of the wanted partitions only.

Usage: ota-extract-remote.py URL OUTDIR PARTITION [PARTITION...]
       ota-extract-remote.py URL --list

Supports the full-OTA operation types REPLACE, REPLACE_BZ, REPLACE_XZ, REPLACE_ZSTD (python zstandard, if
installed) and ZERO. The protobuf manifest is read with a small wire-format decoder (no generated code).
"""
import bz2
import lzma
import os
import struct
import sys
import urllib.request

BLOCK_SIZE_DEFAULT = 4096


class Remote:
    def __init__(self, url):
        self.url = url
        request = urllib.request.Request(url, method='HEAD')
        with urllib.request.urlopen(request) as response:
            self.url = response.geturl()
            self.size = int(response.headers['Content-Length'])

    def read(self, offset, length):
        request = urllib.request.Request(self.url, headers={'Range': f'bytes={offset}-{offset + length - 1}'})
        with urllib.request.urlopen(request) as response:
            data = response.read()
        if len(data) != length:
            raise SystemExit(f'short range read at {offset}: {len(data)} of {length}')
        return data


def zip_member(remote, name):
    """(data offset, size) of a STORED zip member, using the zip64-aware central directory."""
    tail = remote.read(remote.size - 65536 - 22, 65536 + 22) if remote.size > 65558 else remote.read(0, remote.size)
    eocd = tail.rfind(b'PK\x05\x06')
    cd_size, cd_offset = struct.unpack_from('<II', tail, eocd + 12)
    loc = tail.rfind(b'PK\x06\x07')
    if cd_offset == 0xFFFFFFFF and loc != -1:
        z64 = struct.unpack_from('<Q', tail, loc + 8)[0]
        rec = remote.read(z64, 56)
        cd_size, cd_offset = struct.unpack_from('<QQ', rec, 40)
    cd = remote.read(cd_offset, cd_size)
    pos = 0
    while pos < len(cd):
        method, = struct.unpack_from('<H', cd, pos + 10)
        csize, usize = struct.unpack_from('<II', cd, pos + 20)
        nlen, xlen, clen = struct.unpack_from('<HHH', cd, pos + 28)
        local, = struct.unpack_from('<I', cd, pos + 42)
        member = cd[pos + 46:pos + 46 + nlen].decode()
        extra = cd[pos + 46 + nlen:pos + 46 + nlen + xlen]
        if 0xFFFFFFFF in (csize, usize, local):
            e = 0
            while e < len(extra):
                tag, size = struct.unpack_from('<HH', extra, e)
                if tag == 1:
                    fields, f = [], e + 4
                    for value in (usize, csize, local):
                        if value == 0xFFFFFFFF:
                            fields.append(struct.unpack_from('<Q', extra, f)[0]); f += 8
                        else:
                            fields.append(value)
                    usize, csize, local = fields
                e += 4 + size
        if member == name:
            if method != 0:
                raise SystemExit(f'{name} is compressed in the zip (method {method}); this tool needs it stored')
            header = remote.read(local, 30)
            n2, x2 = struct.unpack_from('<HH', header, 26)
            return local + 30 + n2 + x2, usize
        pos += 46 + nlen + xlen + clen
    raise SystemExit(f'{name} not in the zip')


def varint(buf, pos):
    value = shift = 0
    while True:
        byte = buf[pos]; pos += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, pos
        shift += 7


def fields(buf):
    """Protobuf wire format: yields (field number, wire type, value) - value is int or bytes."""
    pos = 0
    while pos < len(buf):
        key, pos = varint(buf, pos)
        number, wire = key >> 3, key & 7
        if wire == 0:
            value, pos = varint(buf, pos)
        elif wire == 2:
            length, pos = varint(buf, pos)
            value, pos = buf[pos:pos + length], pos + length
        elif wire == 1:
            value, pos = struct.unpack_from('<Q', buf, pos)[0], pos + 8
        elif wire == 5:
            value, pos = struct.unpack_from('<I', buf, pos)[0], pos + 4
        else:
            raise SystemExit(f'unsupported protobuf wire type {wire}')
        yield number, wire, value


def manifest_partitions(manifest):
    block_size, partitions = BLOCK_SIZE_DEFAULT, {}
    for number, _, value in fields(manifest):
        if number == 3:
            block_size = value
        elif number == 13:                                   # PartitionUpdate
            name, ops, size = None, [], None
            for n, _, v in fields(value):
                if n == 1:
                    name = v.decode()
                elif n == 8:                                 # InstallOperation
                    op = {'type': 0, 'offset': 0, 'length': 0, 'dst': []}
                    for m, _, w in fields(v):
                        if m == 1:
                            op['type'] = w
                        elif m == 2:
                            op['offset'] = w
                        elif m == 3:
                            op['length'] = w
                        elif m == 6:
                            extent = dict((k, x) for k, _, x in fields(w))
                            op['dst'].append((extent.get(1, 0), extent.get(2, 0)))
                    ops.append(op)
                elif n == 7:                                 # new_partition_info
                    size = dict((k, x) for k, _, x in fields(v)).get(1)
            partitions[name] = (ops, size)
    return block_size, partitions


def decompress(kind, data):
    if kind == 0:
        return data
    if kind == 1:
        return bz2.decompress(data)
    if kind == 8:
        return lzma.decompress(data)
    if kind == 14:
        import zstandard
        return zstandard.ZstdDecompressor().decompress(data, max_output_size=1 << 31)
    raise SystemExit(f'operation type {kind} is not supported (incremental OTA?)')


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    remote = Remote(sys.argv[1])
    base, _ = zip_member(remote, 'payload.bin')
    header = remote.read(base, 24)
    if header[:4] != b'CrAU':
        raise SystemExit('payload.bin has no CrAU magic')
    version, manifest_size = struct.unpack_from('>QQ', header, 4)
    # magic(4) version(8) manifest_size(8) [metadata_signature_size(4) for v2], then the manifest.
    sig_size = struct.unpack_from('>I', header, 20)[0] if version >= 2 else 0
    manifest_at = base + (24 if version >= 2 else 20)
    manifest = remote.read(manifest_at, manifest_size)
    data_base = manifest_at + manifest_size + sig_size
    block_size, partitions = manifest_partitions(manifest)
    if sys.argv[2] == '--list':
        for name, (ops, size) in sorted(partitions.items()):
            print(f'{name:24} {size or 0:>12} bytes  {len(ops)} operations')
        return
    outdir, wanted = sys.argv[2], sys.argv[3:]
    os.makedirs(outdir, exist_ok=True)
    for name in wanted:
        if name not in partitions:
            raise SystemExit(f'{name} not in the payload; --list shows the partitions')
        ops, size = partitions[name]
        image = bytearray(size or 0)
        for op in ops:
            if op['type'] == 6:                              # ZERO
                continue
            blob = decompress(op['type'], remote.read(data_base + op['offset'], op['length']))
            pos = 0
            for start, count in op['dst']:
                end = (start + count) * block_size
                if len(image) < end:
                    image.extend(bytes(end - len(image)))
                chunk = blob[pos:pos + count * block_size]
                image[start * block_size:start * block_size + len(chunk)] = chunk
                pos += count * block_size
        with open(os.path.join(outdir, name + '.img'), 'wb') as handle:
            handle.write(image)
        print(f'{name}: {len(image)} bytes', file=sys.stderr)


if __name__ == '__main__':
    main()

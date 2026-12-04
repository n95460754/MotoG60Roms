#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read a stock Android DTB from the Moto G60 and print what the RAM-only macOS port needs to know:

  1. "DDR Regions" rows for uefi-hanoip/.../MemoryMapLib.c (every no-map carve-out of /reserved-memory),
  2. the DDR banks (/memory),
  3. the largest free contiguous run of RAM: that is where DarwinBoot puts XNU and the macOS RAM disk,
     so it decides how big the RAM root can be (scripts/pack-ramroot.py --budget).

Where to get the DTB (any one):
  * rooted phone:   adb shell su -c 'cat /sys/firmware/fdt' > stock.dtb       (exactly what the kernel got)
  * from images:    the dtb of the stock boot.img / vendor_boot.img of YOUR firmware build
                    (`unpack_bootimg --boot_img vendor_boot.img --out out/` then use out/dtb).
                    A dtb file can hold several concatenated DTBs (one per board revision):
                    this tool lists them all; pick the one whose model/msm-id matches your phone.

  dtb-to-memorymap.py stock.dtb            # all DTBs in the file
  dtb-to-memorymap.py stock.dtb --index 2  # only the third one
  dtb-to-memorymap.py dtbo.img             # carve-outs added by overlays (Motorola puts its own there)
  dtb-to-memorymap.py kernel.dtb --dram 0x80000000:0x180000000   # DTB from a kernel tree: no /memory
"""
import argparse
import struct
import sys

FDT_MAGIC = 0xD00DFEED
FDT_BEGIN_NODE, FDT_END_NODE, FDT_PROP, FDT_NOP, FDT_END = 1, 2, 3, 4, 9


class Node:
    def __init__(self, name, parent=None):
        self.name, self.parent, self.props, self.children = name, parent, {}, []

    def path(self):
        return '/' if self.parent is None else (self.parent.path().rstrip('/') + '/' + self.name)

    def child(self, name):
        for c in self.children:
            if c.name == name or c.name.split('@')[0] == name:
                return c
        return None

    def u32(self, prop, default=None):
        v = self.props.get(prop)
        return struct.unpack('>I', v[:4])[0] if v and len(v) >= 4 else default

    def string(self, prop):
        v = self.props.get(prop)
        return v.split(b'\0')[0].decode(errors='replace') if v else None


def parse_fdt(blob, base=0):
    magic, total, off_struct, off_strings, off_rsv = struct.unpack_from('>5I', blob, base)
    if magic != FDT_MAGIC:
        raise ValueError(f'no FDT magic at 0x{base:x}')
    rsv, p = [], base + off_rsv
    while True:
        addr, size = struct.unpack_from('>QQ', blob, p)
        p += 16
        if addr == 0 and size == 0:
            break
        rsv.append((addr, size))
    root, node, p = None, None, base + off_struct
    while True:
        token = struct.unpack_from('>I', blob, p)[0]
        p += 4
        if token == FDT_BEGIN_NODE:
            end = blob.index(b'\0', p)
            new = Node(blob[p:end].decode(errors='replace'), node)
            if node is None:
                root = new
            else:
                node.children.append(new)
            node = new
            p = base + ((end + 1 - base + 3) & ~3)   # alignment is relative to the DTB, not the file
        elif token == FDT_END_NODE:
            node = node.parent
        elif token == FDT_PROP:
            length, nameoff = struct.unpack_from('>II', blob, p)
            p += 8
            s = base + off_strings + nameoff
            name = blob[s:blob.index(b'\0', s)].decode()
            node.props[name] = bytes(blob[p:p + length])
            p = base + ((p + length - base + 3) & ~3)
        elif token == FDT_NOP:
            continue
        elif token == FDT_END:
            break
        else:
            raise ValueError(f'bad FDT token {token} at 0x{p - 4:x}')
    return root, rsv, total


def find_fdts(blob):
    off = 0
    while True:
        off = blob.find(struct.pack('>I', FDT_MAGIC), off)
        if off < 0:
            return
        try:
            root, rsv, total = parse_fdt(blob, off)
            yield off, root, rsv
            off += max(total, 4)
        except (ValueError, struct.error, IndexError):
            off += 4


def cells(data, acells, scells):
    step = 4 * (acells + scells)
    for i in range(0, len(data) - step + 1, step):
        words = struct.unpack_from(f'>{acells + scells}I', data, i)
        addr = 0
        for w in words[:acells]:
            addr = addr << 32 | w
        size = 0
        for w in words[acells:]:
            size = size << 32 | w
        yield addr, size


def analyse(root, rsv):
    ac, sc = root.u32('#address-cells', 2), root.u32('#size-cells', 1)
    banks = []
    for n in root.children:
        if n.name.split('@')[0] == 'memory' and n.string('device_type') in (None, 'memory') and 'reg' in n.props:
            banks += [(a, s) for a, s in cells(n.props['reg'], ac, sc) if s]
    carve, dynamic = [], []
    rm = root.child('reserved-memory')
    if rm is not None:
        rac, rsc = rm.u32('#address-cells', ac), rm.u32('#size-cells', sc)
        for n in rm.children:
            label = n.name.split('@')[0]
            if 'reg' in n.props:
                for a, s in cells(n.props['reg'], rac, rsc):
                    if s:
                        carve.append((a, s, label, 'no-map' in n.props, n.string('compatible')))
            elif 'size' in n.props:
                size = 0
                for w in struct.unpack(f'>{len(n.props["size"]) // 4}I', n.props['size']):
                    size = size << 32 | w
                dynamic.append((label, size, 'no-map' in n.props))
    # Overlays (dtbo.img): carve-outs added by the phone maker live under /fragment@N/__overlay__/.
    def walk(n):
        if n.parent is not None and n.parent.name == '__overlay__' and 'reg' in n.props \
                and ('no-map' in n.props or 'compatible' not in n.props):
            for a, s in cells(n.props['reg'], 2, 2):
                if s:
                    carve.append((a, s, n.name.split('@')[0], 'no-map' in n.props, n.string('compatible')))
        for c in n.children:
            walk(c)
    walk(root)
    for a, s in rsv:
        carve.append((a, s, 'fdt-rsvmap', True, None))
    carve.sort()
    return banks, carve, dynamic


def free_runs(banks, carve):
    runs = []
    for base, size in sorted(banks):
        cursor, end = base, base + size
        for a, s, *_ in carve:
            if a + s <= cursor or a >= end:
                continue
            if a > cursor:
                runs.append((cursor, a - cursor))
            cursor = max(cursor, a + s)
        if cursor < end:
            runs.append((cursor, end - cursor))
    return runs


def mib(n):
    return f'{n / (1 << 20):.1f} MiB'


def report(root, rsv, out, dram=None):
    banks, carve, dynamic = analyse(root, rsv)
    if not banks and dram:
        banks = [dram]   # the bootloader fills /memory in at boot: kernel-tree DTBs have none
    model = root.string('model') or '?'
    msm = root.props.get('qcom,msm-id')
    msm_txt = ' '.join(f'{x:#x}' for x in struct.unpack(f'>{len(msm) // 4}I', msm)) if msm else '?'
    print(f'// model: {model}   qcom,msm-id: {msm_txt}', file=out)
    print('// DDR banks (/memory):', file=out)
    for a, s in banks:
        print(f'//   0x{a:09X} + 0x{s:09X}  ({mib(s)})', file=out)
    print('\n  // DDR Regions: carve-outs from /reserved-memory (paste into MemoryMapLib.c and review)', file=out)
    for a, s, label, nomap, compat in carve:
        if a > 0xFFFFFFFF or s > 0xFFFFFFFF:
            print(f'  // >4 GiB (needs 64-bit row): {label} 0x{a:X} + 0x{s:X}', file=out)
        name = ('"' + label[:18] + '",').ljust(22)
        kind = 'Reserv, UNCACHED_UNBUFFERED_XN' if nomap else 'Reserv, WRITE_BACK_XN'
        note = '' if nomap else '   // map-able (reusable/CMA): Android could use it, XNU must still avoid it'
        print(f'  {{{name}0x{a:08X}, 0x{s:08X}, AddMem, MEM_RES, UNCACHEABLE, {kind}}},{note}', file=out)
    if dynamic:
        print('\n  // Dynamically placed pools (size only; Linux chose their address at boot, not the firmware):', file=out)
        for label, size, nomap in dynamic:
            print(f'  //   {label}: {mib(size)}{" no-map" if nomap else ""}', file=out)
    if not banks:
        print('\n// No /memory banks in this DTB (the bootloader adds them at boot).', file=out)
        print('// Pass --dram 0x80000000:0x180000000 (6 GiB phone) to get the free runs.', file=out)
        return 0
    runs = sorted(free_runs(banks, carve), key=lambda r: r[1], reverse=True)
    total = sum(s for _, s in banks)
    reserved = sum(s for a, s, *_ in carve)
    print(f'\n// RAM total {mib(total)}, carved out {mib(reserved)}, free {mib(total - reserved)}', file=out)
    print('// Largest free runs (DarwinBoot gives XNU the largest one):', file=out)
    for a, s in runs[:6]:
        print(f'//   0x{a:09X} .. 0x{a + s:09X}  {mib(s)}', file=out)
    return runs[0][1] if runs else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dtb')
    ap.add_argument('--index', type=int, help='only the N-th DTB of the file (0-based)')
    ap.add_argument('--dram', metavar='BASE:SIZE', help='DDR to assume when the DTB has no /memory node')
    args = ap.parse_args(argv)
    with open(args.dtb, 'rb') as f:
        blob = f.read()
    found = list(find_fdts(blob))
    if not found:
        print('no device tree found', file=sys.stderr)
        return 1
    for i, (off, root, rsv) in enumerate(found):
        if args.index is not None and i != args.index:
            continue
        print(f'// ===== DTB #{i} at file offset 0x{off:x} =====')
        dram = tuple(int(v, 0) for v in args.dram.split(':')) if args.dram else None
        report(root, rsv, sys.stdout, dram)
        print()
    return 0


if __name__ == '__main__':
    sys.exit(main())

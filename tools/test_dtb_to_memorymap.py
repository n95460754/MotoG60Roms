#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""python3 -m unittest tools/test_dtb_to_memorymap.py  (builds a small FDT in memory; no dtc needed)"""
import importlib.util
import io
import os
import struct
import unittest

spec = importlib.util.spec_from_file_location(
    'dtbmm', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dtb-to-memorymap.py'))
dtbmm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dtbmm)


class FdtWriter:
    def __init__(self):
        self.struct, self.strings, self.offsets = bytearray(), bytearray(), {}

    def _u32(self, v):
        self.struct += struct.pack('>I', v)

    def begin(self, name):
        self._u32(1)
        self.struct += name.encode() + b'\0'
        while len(self.struct) % 4:
            self.struct += b'\0'

    def end(self):
        self._u32(2)

    def prop(self, name, value):
        if name not in self.offsets:
            self.offsets[name] = len(self.strings)
            self.strings += name.encode() + b'\0'
        self._u32(3)
        self.struct += struct.pack('>II', len(value), self.offsets[name]) + value
        while len(self.struct) % 4:
            self.struct += b'\0'

    def blob(self, rsvmap=()):
        self._u32(9)
        rsv = b''.join(struct.pack('>QQ', a, s) for a, s in rsvmap) + bytes(16)
        off_rsv = 40
        off_struct = off_rsv + len(rsv)
        off_strings = off_struct + len(self.struct)
        total = off_strings + len(self.strings)
        header = struct.pack('>10I', 0xD00DFEED, total, off_struct, off_strings, off_rsv, 17, 16, 0,
                             len(self.strings), len(self.struct))
        return header + rsv + bytes(self.struct) + bytes(self.strings)


def u32s(*v):
    return struct.pack(f'>{len(v)}I', *v)


def build():
    w = FdtWriter()
    w.begin('')
    w.prop('#address-cells', u32s(2))
    w.prop('#size-cells', u32s(2))
    w.prop('model', b'Qualcomm Technologies, Inc. SM7150 hanoip\0')
    w.prop('qcom,msm-id', u32s(365, 0x10000))
    w.begin('memory')
    w.prop('device_type', b'memory\0')
    # 0x80000000 + 2 GiB and 0x100000000 + 4 GiB
    w.prop('reg', u32s(0, 0x80000000, 0, 0x80000000, 1, 0, 1, 0))
    w.end()
    w.begin('reserved-memory')
    w.prop('#address-cells', u32s(2))
    w.prop('#size-cells', u32s(2))
    w.begin('hyp_region@85700000')
    w.prop('no-map', b'')
    w.prop('reg', u32s(0, 0x85700000, 0, 0x600000))
    w.end()
    w.begin('pil_region@8ab00000')
    w.prop('no-map', b'')
    w.prop('reg', u32s(0, 0x8AB00000, 0, 0xDA00000))
    w.end()
    w.begin('linux,cma')
    w.prop('compatible', b'shared-dma-pool\0')
    w.prop('reusable', b'')
    w.prop('size', u32s(0, 0x2000000))
    w.end()
    w.end()
    w.end()
    return w.blob(rsvmap=[(0x9C000000, 0x1800000)])


class Test(unittest.TestCase):
    def test_report(self):
        blob = b'padding!' + build() + build()          # two concatenated DTBs, like a real dtb file
        found = list(dtbmm.find_fdts(blob))
        self.assertEqual(len(found), 2)
        _, root, rsv = found[0]
        out = io.StringIO()
        largest = dtbmm.report(root, rsv, out)
        text = out.getvalue()
        self.assertIn('SM7150 hanoip', text)
        self.assertIn('"hyp_region",', text)
        self.assertIn('0x85700000, 0x00600000', text)
        self.assertIn('0x8AB00000, 0x0DA00000', text)
        self.assertIn('"fdt-rsvmap",', text)
        self.assertIn('linux,cma: 32.0 MiB', text)
        self.assertEqual(largest, 4 << 30)                  # the high bank is the largest free run
        banks, carve, _ = dtbmm.analyse(root, rsv)
        runs = dtbmm.free_runs(banks, carve)
        self.assertIn((0x80000000, 0x5700000), runs)
        self.assertIn((0x9D800000, 0x80000000 + 0x80000000 - 0x9D800000), runs)

    def test_overlay_and_no_memory(self):
        w = FdtWriter()
        w.begin('')
        w.prop('model', b'hanoip\0')
        w.begin('fragment@28')
        w.begin('__overlay__')
        w.begin('ramoops_mem')
        w.prop('no-map', b'')
        w.prop('reg', u32s(0, 0xAF000000, 0, 0xBF800))
        w.end()
        w.end()
        w.end()
        w.end()
        _, root, rsv = next(dtbmm.find_fdts(w.blob()))
        out = io.StringIO()
        self.assertEqual(dtbmm.report(root, rsv, out), 0)
        self.assertIn('"ramoops_mem",', out.getvalue())
        self.assertIn('0xAF000000, 0x000BF800', out.getvalue())
        self.assertIn('No /memory banks', out.getvalue())
        out = io.StringIO()
        largest = dtbmm.report(root, rsv, out, dram=(0x80000000, 0x180000000))
        self.assertEqual(largest, 0x200000000 - 0xAF0BF800)


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""python3 -m unittest scripts/test_pack_ramroot.py"""
import importlib.util
import os
import random
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    'pack', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pack-ramroot.py'))
pack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pack)


class Test(unittest.TestCase):
    def test_round_trip(self):
        rnd = random.Random(7)
        data = bytearray(pack.PAGE * 37 + 123)          # odd tail on purpose
        for page in (0, 3, 4, 20, 37):
            start = page * pack.PAGE
            for i in range(start, min(start + 100, len(data))):
                data[i] = rnd.randrange(1, 256)
        with tempfile.TemporaryDirectory() as tmp:
            src, out = os.path.join(tmp, 'root.img'), os.path.join(tmp, 'root.sparse')
            with open(src, 'wb') as f:
                f.write(data)
            self.assertEqual(pack.main([src, '-o', out]), 0)
            with open(out, 'rb') as f:
                blob = f.read()
        self.assertEqual(pack.expand(blob), bytes(data))
        stored = (len(blob) - pack.HEADER.size - (38 + 7) // 8)
        self.assertEqual(stored, 4 * pack.PAGE + 123)           # 4 full pages + the 123-byte tail, unpadded

    def test_budget(self):
        mib = pack.MIB
        ok, _ = pack.budget(1500 * mib, 500 * mib, 1024 * mib, 4500 * mib)
        self.assertTrue(ok)
        ok, lines = pack.budget(3000 * mib, 900 * mib, 512 * mib, 4500 * mib)
        self.assertFalse(ok)
        self.assertIn('TOO BIG', lines[1])
        self.assertIn('TOO LITTLE', lines[2])


if __name__ == '__main__':
    unittest.main()

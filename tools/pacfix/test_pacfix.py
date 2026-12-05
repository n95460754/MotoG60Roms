#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for pacfix. Encodings below were produced by LLVM's assembler (llvm-mc, -mattr=+v8.5a,+pauth...).

    python3 -m unittest tools/pacfix/test_pacfix.py
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pacfix  # noqa: E402


def le(*b):
    return struct.unpack('<I', bytes(b))[0]


# (llvm-mc bytes of the arm64e instruction, expected kind, expected ARMv8.2 replacement or None)
VECTORS = [
    (le(0xff, 0x0b, 0x5f, 0xd6), 'retaa/retab', le(0xc0, 0x03, 0x5f, 0xd6)),           # retaa -> ret
    (le(0xff, 0x0f, 0x5f, 0xd6), 'retaa/retab', le(0xc0, 0x03, 0x5f, 0xd6)),           # retab -> ret
    (le(0x22, 0x08, 0x1f, 0xd7), 'bra', 0xD61F0000 | 1 << 5),                          # braa x1, x2 -> br x1
    (le(0x7f, 0x0c, 0x1f, 0xd7), 'bra', 0xD61F0000 | 3 << 5),                          # brab x3, sp -> br x3
    (le(0x9f, 0x08, 0x1f, 0xd6), 'braz', 0xD61F0000 | 4 << 5),                         # braaz x4
    (le(0xbf, 0x0c, 0x1f, 0xd6), 'braz', 0xD61F0000 | 5 << 5),                         # brabz x5
    (le(0xc7, 0x08, 0x3f, 0xd7), 'blra', 0xD63F0000 | 6 << 5),                         # blraa x6, x7 -> blr x6
    (le(0x09, 0x0d, 0x3f, 0xd7), 'blra', 0xD63F0000 | 8 << 5),                         # blrab x8, x9
    (le(0x5f, 0x09, 0x3f, 0xd6), 'blraz', 0xD63F0000 | 10 << 5),                       # blraaz x10
    (le(0x7f, 0x0d, 0x3f, 0xd6), 'blraz', 0xD63F0000 | 11 << 5),                       # blrabz x11
    (le(0xff, 0x0b, 0x9f, 0xd6), 'eretaa/eretab!', None),
    (le(0x41, 0x00, 0xc1, 0xda), 'pac/aut', pacfix.NOP),                               # pacia x1, x2
    (le(0xe1, 0x07, 0xc1, 0xda), 'pac/aut', pacfix.NOP),                               # pacib x1, sp
    (le(0x07, 0x1d, 0xc1, 0xda), 'pac/aut', pacfix.NOP),                               # autdb x7, x8
    (le(0xe9, 0x23, 0xc1, 0xda), 'pac/aut', pacfix.NOP),                               # paciza x9
    (le(0xea, 0x3f, 0xc1, 0xda), 'pac/aut', pacfix.NOP),                               # autdzb x10
    (le(0xeb, 0x43, 0xc1, 0xda), 'xpac', pacfix.NOP),                                  # xpaci x11
    (le(0xec, 0x47, 0xc1, 0xda), 'xpac', pacfix.NOP),                                  # xpacd x12
    (le(0x41, 0x30, 0xc3, 0x9a), 'pacga', 0xAA1F03E1),                                 # pacga x1,.. -> mov x1, xzr
    (le(0x41, 0x24, 0x20, 0xf8), 'ldra', le(0x41, 0x08, 0x40, 0xf9)),                  # ldraa x1,[x2,#16] -> ldr
    (le(0x41, 0xf4, 0x7f, 0xf8), 'ldra', le(0x41, 0x80, 0x5f, 0xf8)),                  # ldraa #-8 -> ldur #-8
    (le(0x41, 0x2c, 0x20, 0xf8), 'ldra', le(0x41, 0x0c, 0x41, 0xf8)),                  # ldraa #16! -> ldr #16!
    (le(0xe3, 0xf7, 0xbf, 0xf8), 'ldra', 0xF9400000 | 511 << 10 | 31 << 5 | 3),        # ldrab x3,[sp,#4088]
    (le(0x41, 0x04, 0x60, 0xf8), 'ldra-far!', None),                                   # ldraa #-4096
    (le(0xa4, 0x0c, 0xfc, 0xf8), 'ldra-far!', None),                                   # ldrab #-512!
    (le(0x20, 0x00, 0x7e, 0x1e), 'fjcvtzs!', None),
    (le(0x1f, 0x40, 0x00, 0xd5), 'flagm!', None),                                      # cfinv
    (le(0x5f, 0x40, 0x00, 0xd5), 'flagm!', None),                                      # axflag
    (le(0x3f, 0x40, 0x00, 0xd5), 'flagm!', None),                                      # xaflag
    (le(0x22, 0x84, 0x01, 0xba), 'flagm!', None),                                      # rmif
    (le(0x4d, 0x08, 0x00, 0x3a), 'flagm!', None),                                      # setf8 w2
    (le(0x6d, 0x48, 0x00, 0x3a), 'flagm!', None),                                      # setf16 w3
    (le(0x20, 0x40, 0x28, 0x1e), 'frint32/64!', None),                                 # frint32z s0, s1
    (le(0x62, 0xc0, 0x69, 0x1e), 'frint32/64!', None),                                 # frint64x d2, d3
    (le(0xff, 0x30, 0x03, 0xd5), 'sb', pacfix.ISB),
    (le(0xa2, 0x42, 0x1b, 0xd5), 'dit/ssbs', pacfix.NOP),                              # msr DIT, x2
    (le(0xa3, 0x42, 0x3b, 0xd5), 'dit/ssbs', 0xAA1F03E3),                              # mrs x3, DIT -> mov x3, xzr
    (le(0x5f, 0x41, 0x03, 0xd5), 'dit/ssbs', pacfix.NOP),                              # msr DIT, #1
    (le(0xc4, 0x42, 0x1b, 0xd5), 'dit/ssbs', pacfix.NOP),                              # msr SSBS, x4
    (le(0xc5, 0x42, 0x3b, 0xd5), 'dit/ssbs', 0xAA1F03E5),                              # mrs x5, SSBS
    (le(0x3f, 0x40, 0x03, 0xd5), 'dit/ssbs', pacfix.NOP),                              # msr SSBS, #0
    (le(0x41, 0x80, 0x5f, 0xd9), 'rcpc2!', None),                                      # ldapur x1,[x2,#-8]
    (le(0x41, 0x00, 0x40, 0x19), 'ldapur', le(0x41, 0xc0, 0xbf, 0x38)),                # ldapurb -> ldaprb
    (le(0x41, 0x40, 0x00, 0x59), 'rcpc2!', None),                                      # stlurh #4
    (le(0xc5, 0x00, 0x80, 0x19), 'rcpc2!', None),                                      # ldapursb x5 (no LDAPR form)
]

FINE_ON_ARMV82 = [
    le(0x3f, 0x23, 0x03, 0xd5),   # paciasp   (HINT space: already a NOP on v8.2)
    le(0xff, 0x23, 0x03, 0xd5),   # autibsp
    le(0xc0, 0x03, 0x5f, 0xd6),   # ret
    le(0x41, 0x08, 0x40, 0xf9),   # ldr x1, [x2, #16]
    le(0x41, 0xc0, 0xbf, 0xf8),   # ldapr x1, [x2]   (LRCPC: present on A76 and A55)
    le(0x41, 0xfc, 0x9f, 0xc8),   # stlr x1, [x2]
    0xD63F0100,                   # blr x8
    0xD61F0100,                   # br x8
    0xD503201F,                   # nop
    le(0x81, 0x42, 0x38, 0xd5),   # mrs x1, UAO   (ARMv8.2: present)
    le(0x7f, 0x41, 0x00, 0xd5),   # msr UAO, #1
    le(0x9f, 0x41, 0x00, 0xd5),   # msr PAN, #1
]


class Classify(unittest.TestCase):
    def test_vectors(self):
        for insn, kind, new in VECTORS:
            with self.subTest(insn=f'{insn:08x}'):
                self.assertEqual(pacfix.classify(insn), (kind, new))

    def test_untouched(self):
        for insn in FINE_ON_ARMV82:
            with self.subTest(insn=f'{insn:08x}'):
                self.assertEqual(pacfix.classify(insn), (None, None))

    def test_xaflag_is_not_ssbs(self):
        """XAFLAG (op1 0) and MSR SSBS, #imm (op1 3) differ only in op1."""
        self.assertEqual(pacfix.classify(0xD500403F)[0], 'flagm!')
        self.assertEqual(pacfix.classify(0xD503403F)[0], 'dit/ssbs')

    def test_key_sysregs_only_with_kernel(self):
        msr = le(0x01, 0x21, 0x18, 0xd5)   # msr APIAKeyLo_EL1, x1
        mrs = le(0x22, 0x23, 0x38, 0xd5)   # mrs x2, APGAKeyHi_EL1
        self.assertEqual(pacfix.classify(msr), ('pac-key-sysreg', None))
        self.assertEqual(pacfix.classify(msr, kernel=True), ('pac-key-sysreg', pacfix.NOP))
        self.assertEqual(pacfix.classify(mrs, kernel=True), ('pac-key-sysreg', 0xAA1F03E2))

    def test_kernel_apple_regs_actlr_tlbi(self):
        """Kernel only: Apple S3_5_C15 registers, ACTLR_EL1 writes, ARMv8.4 TLBI OS/range (hanoip scan)."""
        cases = [
            (0xD53DF2C8, 'apple-impdef-sysreg', 0xAA1F03E8),   # mrs x8, S3_5_C15_C2_6 -> mov x8, xzr
            (0xD51DF2C8, 'apple-impdef-sysreg', pacfix.NOP),   # msr S3_5_C15_C2_6, x8
            (0xD5181020, 'actlr-write', pacfix.NOP),           # msr ACTLR_EL1, x0
            (0xD5088128, 'tlbi-os', 0xD5088328),               # tlbi vae1os, x8 -> tlbi vae1is, x8
            (0xD508811F, 'tlbi-os', 0xD508831F),               # tlbi vmalle1os -> tlbi vmalle1is
            (0xD5088528, 'tlbi-range', 0xD508831F),            # tlbi rvae1os, x8 -> tlbi vmalle1is
        ]
        for insn, kind, new in cases:
            self.assertEqual(pacfix.classify(insn, kernel=True), (kind, new), f'{insn:08x}')
            self.assertEqual(pacfix.classify(insn), (None, None), f'{insn:08x} user space untouched')
            self.assertEqual(pacfix.classify(new, kernel=True), (None, None), f'{new:08x} idempotent')
        self.assertEqual(pacfix.classify(0xD5381020, kernel=True), (None, None))   # mrs x0, ACTLR_EL1 stays
        self.assertEqual(pacfix.classify(0xD508831F, kernel=True), (None, None))   # tlbi vmalle1is stays

    def test_sha3_eor3_bcax_stubs_compute_the_same(self):
        """EOR3/BCAX stubs, run on a model of V0-V31 and the stack, for operand aliasing cases (hanoip panic:
        undefined instruction ce0148d7 = EOR3 in FairPlayIOKit)."""
        import random
        mask = (1 << 128) - 1

        def run(words, v):
            stack = []
            for w in words:
                d, n, m = w & 31, (w >> 5) & 31, (w >> 16) & 31
                if w & 0xFFFFFFE0 == 0x3C9F0FE0:
                    stack.append(v[d])                               # STR Qt, [SP, #-16]!
                elif w & 0xFFFFFFE0 == 0x3CC107E0:
                    v[d] = stack.pop()                               # LDR Qt, [SP], #16
                elif w & 0xFFE0FC00 == 0x6E201C00:
                    v[d] = v[n] ^ v[m]                               # EOR
                elif w & 0xFFE0FC00 == 0x4E601C00:
                    v[d] = v[n] & ~v[m] & mask                       # BIC
                else:
                    self.fail(f'unexpected stub word {w:08x}')
            self.assertEqual(stack, [])
        rng = random.Random(7)
        for bcax in (False, True):
            for regs in [(0, 1, 2, 3), (18, 19, 7, 18), (1, 2, 3, 1), (5, 5, 6, 7), (5, 6, 5, 7), (31, 30, 29, 28),
                         (0, 0, 0, 0), (4, 4, 4, 9), (31, 31, 31, 31), (2, 3, 3, 3)]:
                d, n, m, a = regs
                insn = (0xCE200000 if bcax else 0xCE000000) | m << 16 | a << 10 | n << 5 | d
                self.assertEqual(pacfix.classify(insn)[0], 'bcax!' if bcax else 'eor3!')
                v = [rng.getrandbits(128) for _ in range(32)]
                want = list(v)
                want[d] = (v[n] ^ (v[m] & ~v[a] & mask)) if bcax else (v[n] ^ v[m] ^ v[a])
                run(pacfix.stub_for(insn), v)
                self.assertEqual(v, want, f'{"bcax" if bcax else "eor3"} {regs}')

    def test_no_replacement_is_itself_flagged(self):
        """A rewritten instruction must never be rewritten again (idempotent)."""
        for _, _, new in VECTORS:
            if new is not None:
                self.assertEqual(pacfix.classify(new, kernel=True), (None, None), f'{new:08x}')


ASM = r'''
    .section __TEXT,__text,regular,pure_instructions
    .globl _f
_f:
    pacibsp
    braa x1, x2
    blraaz x3
    ldraa x4, [x5, #16]
    pacga x6, x7, x8
    autibsp
    retab
    .section __TEXT,__cstring,cstring_literals
_s:
    .long 0xd65f0fff          ; the bytes of RETAB inside a string: must NOT be touched
'''


@unittest.skipUnless(shutil.which('llvm-mc') and shutil.which('llvm-objdump'), 'needs llvm-mc and llvm-objdump')
class MachO(unittest.TestCase):
    def test_rewrite_object(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, obj, out = (os.path.join(tmp, n) for n in ('t.s', 't.o', 'fixed.o'))
            with open(src, 'w') as f:
                f.write(ASM)
            subprocess.run(['llvm-mc', '-triple=arm64e-apple-macos', '-mattr=+v8.5a,+pauth', '-filetype=obj',
                            src, '-o', obj], check=True)
            pacfix.main(['rewrite', obj, '-o', out])
            dis = subprocess.run(['llvm-objdump', '-d', '--mattr=+v8.5a,+pauth', out],
                                 check=True, capture_output=True, text=True).stdout
            for gone in ('braa', 'blraaz', 'ldraa', 'pacga', 'retab'):
                self.assertNotIn(gone, dis)
            for present in ('br\tx1', 'blr\tx3', 'ldr\tx4, [x5, #0x10]', 'mov\tx6, xzr', 'ret'):
                self.assertIn(present, dis)
            with open(out, 'rb') as f:
                data = f.read()
            self.assertIn(struct.pack('<I', 0xD65F0FFF), data, '__cstring bytes were modified')


def tiny_macho(sections, blob):
    """A minimal arm64 MH_EXECUTE with one segment; sections = [(name, offset, size, flags)]."""
    nsect = len(sections)
    seg = struct.pack('<II16sQQQQiiII', 0x19, 72 + 80 * nsect, b'__TEXT', 0, len(blob), 0, len(blob), 5, 5, nsect, 0)
    for name, off, size, flags in sections:
        seg += struct.pack('<16s16sQQIIIIIIII', name.encode(), b'__TEXT', off, size, off, 2, 0, 0, flags, 0, 0, 0)
    header = struct.pack('<IiiIIIII', 0xFEEDFACF, 0x0100000C, 2, 2, 1, len(seg), 0, 0)
    out = bytearray(blob)
    out[:len(header) + len(seg)] = header + seg
    return out


class Umbrella(unittest.TestCase):
    def test_code_section_spanning_data_is_skipped(self):
        retab = struct.pack('<I', 0xD65F0FFF)
        blob = bytearray(0x800)              # header + load commands take the first 0x158 bytes
        blob[0x400:0x404] = retab            # real code
        blob[0x600:0x604] = retab            # same bytes inside a string table
        data = tiny_macho([('__text', 0x400, 0x100, pacfix.S_ATTR_PURE_INSTRUCTIONS),
                           ('__umbrella', 0x600, 0x200, pacfix.S_ATTR_PURE_INSTRUCTIONS),
                           ('__cstring', 0x600, 0x100, 2)], blob)
        skipped = []
        ranges = pacfix.code_ranges(data, skipped)
        self.assertEqual([r[0] for r in ranges], [0x400])
        self.assertEqual(len(skipped), 1)
        stats, _, _ = pacfix.patch(data, ranges)
        self.assertEqual(stats['retaa/retab'], 1)
        self.assertEqual(data[0x600:0x604], retab)

    def test_sha3_word_among_scalar_words_is_data(self):
        """EOR3 next to NEON code gets a stub; the same word among scalar words (a Libm table) stays."""
        eor3 = struct.pack('<I', 0xCE0148D7)
        neon_and = struct.pack('<I', 0x4E321E12)            # and v18.16b, v16.16b, v18.16b
        scalar = struct.pack('<I', 0x3D0D2407)              # str b7, [x0, #841] (what the table bytes decode as)
        blob = bytearray(0x800)
        blob[0x400:0x40C] = neon_and + eor3 + neon_and      # code
        blob[0x600:0x60C] = scalar + eor3 + scalar          # table
        data = tiny_macho([('__text', 0x400, 0x300, pacfix.S_ATTR_PURE_INSTRUCTIONS)], blob)
        _, todo, far = pacfix.patch(data, pacfix.code_ranges(data))
        self.assertEqual([f[0] for f in far], [0x404])
        self.assertEqual(todo['eor3!'], 1)

    def test_unflagged_text_in_executable_segment_is_code(self):
        """XNU's __KLD,__text has flags 0 but runs in arm_init (it stopped XNU on hanoip)."""
        retab = struct.pack('<I', 0xD65F0FFF)
        blob = bytearray(0x800)
        blob[0x400:0x404] = retab            # __text without instruction attributes
        blob[0x600:0x604] = retab            # __const: data, also without attributes
        data = tiny_macho([('__text', 0x400, 0x100, 0), ('__const', 0x600, 0x100, 0)], blob)
        ranges = pacfix.code_ranges(data)
        self.assertEqual([r[0] for r in ranges], [0x400])
        stats, _, _ = pacfix.patch(data, ranges)
        self.assertEqual(stats['retaa/retab'], 1)
        self.assertEqual(data[0x600:0x604], retab)


TRAMPOLINE_ASM = r'''
    .section __TEXT,__text,regular,pure_instructions
    .globl _g
_g:
    ldapur x1, [x2, #-8]
    stlur w3, [x4, #255]
    ldapursb x5, [x6, #3]
    ldraa x7, [x8, #-4096]
    ldrab x9, [x10, #-512]!
    stlur x11, [sp, #8]
    ldapur wzr, [x12, #104]
    ret
    .section __TEXT,__pacfix_cave
    .space 256
'''


@unittest.skipUnless(shutil.which('llvm-mc') and shutil.which('llvm-objdump'), 'needs llvm-mc and llvm-objdump')
class Trampolines(unittest.TestCase):
    def test_stubs(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, obj, out = (os.path.join(tmp, n) for n in ('t.s', 't.o', 'fixed.o'))
            with open(src, 'w') as f:
                f.write(TRAMPOLINE_ASM)
            subprocess.run(['llvm-mc', '-triple=arm64e-apple-macos', '-mattr=+v8.5a,+pauth,+rcpc-immo',
                            '-filetype=obj', src, '-o', obj], check=True)
            pacfix.main(['rewrite', obj, '-o', out])
            dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', '--mattr=+v8.5a,+rcpc', out,
                                  '--section=__text', '--section=__pacfix_cave'],
                                 check=True, capture_output=True, text=True).stdout
        lines = [l.split(':', 1)[1].split(';')[0].strip() for l in dis.splitlines() if re.match(r'\s+[0-9a-f]+:', l)]
        text = '\n'.join(lines)
        for gone in ('ldapur', 'stlur\tw3', 'ldapursb', 'ldraa', 'ldrab'):
            self.assertNotIn(gone, text)
        self.assertNotIn('stlur', text)
        expected = [
            ['ldur\tx1, [x2, #-0x8]', 'dmb\tishld'],
            ['dmb\tish', 'stur\tw3, [x4, #0xff]', 'dmb\tish'],
            ['ldursb\tx5, [x6, #0x3]', 'dmb\tishld'],
            ['dmb\tish', 'stur\tx11, [sp, #0x8]', 'dmb\tish'],
            ['ldur\twzr, [x12, #0x68]', 'dmb\tishld'],
            ['sub\tx7, x8, #0x1, lsl #12', 'ldr\tx7, [x7]'],
            ['sub\tx10, x10, #0x200', 'ldr\tx9, [x10]'],
        ]
        for seq in expected:
            hits = [i for i in range(len(lines)) if lines[i:i + len(seq)] == seq]
            self.assertEqual(len(hits), 1, seq)
            i = hits[0]
            self.assertTrue(lines[i + len(seq)].startswith('b\t'), lines[i + len(seq)])
        # Every original slot now branches into the cave, and every stub branches back to the next slot.
        self.assertEqual(sum(1 for l in lines[:8] if l.startswith('b\t')), 7)
        self.assertEqual(lines[7], 'ret')


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""pacfix: make arm64e (Apple, ARMv8.5) machine code run on the Moto G60's Cortex-A76/A55 (ARMv8.2).

Why this exists
---------------
macOS 26 is built for Apple cores (ARMv8.5 + pointer authentication). The Pixel 8a (Cortex-X3/A715)
and the Xiaomi "sheng" (Snapdragon 8 Gen 2) that the reference ports run on have PAC in hardware.
The Moto G60's Snapdragon 732G (2x Cortex-A76 + 6x Cortex-A55) does NOT: it is ARMv8.2.

* PAC instructions in the HINT space (PACIASP, AUTIBSP, XPACLRI, BTI...) already run as NOPs. Fine.
* PAC instructions outside the HINT space (RETAB, BLRAA, LDRAA, PACIA x1,x2, PACGA...) are UNDEFINED
  on ARMv8.2: every one of them would kill the process (SIGILL) or panic the kernel.
* A few ARMv8.3-8.5 extras that clang emits for -mcpu=apple-m1 are UNDEFINED too
  (FJCVTZS, CFINV/RMIF/SETF, FRINT32/64, LDAPUR/STLUR with an offset, SB).

Strategy (see docs/pac-less-cpu.md): pointers are simply never signed. Then every "sign" and
"authenticate" operation is the identity, and an authenticated branch/load is a plain one.

    rewritten here (1 instruction -> 1 instruction, fast):
        RETAA/RETAB            -> RET
        BRAA/BRAB/BRAAZ/BRABZ  -> BR  Xn
        BLRAA/BLRAB/BLRAAZ/... -> BLR Xn
        PAC*/AUT* Xd, Xn       -> NOP        XPACI/XPACD -> NOP
        PACGA Xd, Xn, Xm       -> MOV Xd, XZR   (the "signature" is always 0, consistently)
        LDRAA/LDRAB            -> LDR / LDUR / LDR pre-index, when the offset fits
        LDAPUR/STLUR #0        -> LDAPR / STLR
        SB                     -> ISB
        MSR/MRS AP*Key_EL1     -> NOP / MOV Xt, XZR   (kernel code only, --kernel)
    left in place and reported (the kernel's trap emulator, kernel/a76emu, handles them):
        LDRAA with an offset that no plain LDR can encode, FJCVTZS, CFINV, RMIF, SETF8/16,
        AXFLAG/XAFLAG, FRINT32/64 (scalar), LDAPUR/STLUR with an offset, ERETAA/ERETAB.

Usage
-----
    pacfix.py scan    FILE [FILE...]            # count what would change, change nothing
    pacfix.py rewrite FILE -o OUT [--kernel]    # write a patched copy
    pacfix.py rewrite FILE -o OUT --raw 0x1000:0x4000   # patch a raw byte range (e.g. a dyld cache
                                                        # __text range you got from `ipsw dyld macho`)

Mach-O support: thin 64-bit, FAT, MH_FILESET kernelcaches (every LC_FILESET_ENTRY is followed).
Only sections flagged as containing instructions are touched, so __cstring/__const bytes that happen
to look like an instruction are never modified.

Rewriting breaks code signatures: re-sign ad hoc (ldid -S / codesign -f -s -) and boot with the
relaxed AMFI policy the reference port already uses for its own drivers.
"""
import argparse
import struct
import sys
from collections import Counter

NOP = 0xD503201F
RET = 0xD65F03C0
ISB = 0xD5033FDF

# ------------------------------------------------------------------------------------------------
# Instruction classification
# ------------------------------------------------------------------------------------------------


def _sext(value, bits):
    sign = 1 << (bits - 1)
    return (value & (sign - 1)) - (value & sign)


def classify(insn, kernel=False):
    """Return (kind, replacement). replacement is None when the instruction must be left in place
    (either it is fine on ARMv8.2, or only the trap emulator can handle it: kind ends in '!')."""
    rn = (insn >> 5) & 31
    rd = insn & 31

    # --- authenticated returns / branches -------------------------------------------------------
    if insn in (0xD65F0BFF, 0xD65F0FFF):
        return 'retaa/retab', RET
    if insn in (0xD69F0BFF, 0xD69F0FFF):
        return 'eretaa/eretab!', None
    if insn & 0xFFFFF81F == 0xD61F081F:                      # BRAAZ / BRABZ Xn
        return 'braz', 0xD61F0000 | rn << 5
    if insn & 0xFFFFF81F == 0xD63F081F:                      # BLRAAZ / BLRABZ Xn
        return 'blraz', 0xD63F0000 | rn << 5
    if insn & 0xFFFFF800 == 0xD71F0800:                      # BRAA / BRAB Xn, Xm|SP
        return 'bra', 0xD61F0000 | rn << 5
    if insn & 0xFFFFF800 == 0xD73F0800:                      # BLRAA / BLRAB Xn, Xm|SP
        return 'blra', 0xD63F0000 | rn << 5

    # --- data-processing (1 source) PAC: PACIA..AUTDZB, XPACI, XPACD ----------------------------
    if insn & 0xFFFFC000 == 0xDAC10000:                      # opcode 0..15
        return 'pac/aut', NOP
    if insn & 0xFFFFFBE0 == 0xDAC143E0:                      # XPACI / XPACD
        return 'xpac', NOP
    if insn & 0xFFE0FC00 == 0x9AC03000:                      # PACGA Xd, Xn, Xm|SP
        return 'pacga', 0xAA1F03E0 | rd                      # MOV Xd, XZR

    # --- LDRAA / LDRAB ---------------------------------------------------------------------------
    if insn & 0xFF200400 == 0xF8200400:
        s = (insn >> 22) & 1
        imm9 = (insn >> 12) & 0x1FF
        offset = _sext(s << 9 | imm9, 10) * 8
        writeback = (insn >> 11) & 1
        if not writeback:
            if 0 <= offset <= 4095 * 8:
                return 'ldra', 0xF9400000 | (offset // 8) << 10 | rn << 5 | rd       # LDR (uimm)
            if -256 <= offset < 0:
                return 'ldra', 0xF8400000 | (offset & 0x1FF) << 12 | rn << 5 | rd     # LDUR
        elif -256 <= offset <= 255:
            return 'ldra', 0xF8400C00 | (offset & 0x1FF) << 12 | rn << 5 | rd         # LDR pre-index
        return 'ldra-far!', None

    # --- PAC key system registers (EL1 only) ----------------------------------------------------
    if insn & 0xFFDFF000 == 0xD5182000:                      # MSR/MRS S3_0_C2_C<m>_<op2>
        crm = (insn >> 8) & 0xF
        op2 = (insn >> 5) & 7
        if crm in (1, 2) or (crm == 3 and op2 in (0, 1)):
            if not kernel:
                return 'pac-key-sysreg', None
            if insn & (1 << 21):                             # MRS Xt, AP*Key -> MOV Xt, XZR
                return 'pac-key-sysreg', 0xAA1F03E0 | rd
            return 'pac-key-sysreg', NOP

    # --- RCpc with immediate offset (FEAT_LRCPC2) ------------------------------------------------
    if insn & 0x3F200C00 == 0x19000000:
        size = insn >> 30
        opc = (insn >> 22) & 3
        imm9 = (insn >> 12) & 0x1FF
        if imm9 == 0 and opc == 0:
            return 'stlur', size << 30 | 0x089FFC00 | rn << 5 | rd        # STLR
        if imm9 == 0 and opc == 1:
            return 'ldapur', size << 30 | 0x38BFC000 | rn << 5 | rd       # LDAPR
        return 'rcpc2!', None

    # --- ARMv8.3-8.5 extras that only the trap emulator can do ---------------------------------
    if insn & 0xFFFFFC00 == 0x1E7E0000:
        return 'fjcvtzs!', None
    if insn in (0xD500401F, 0xD500403F, 0xD500405F):
        return 'flagm!', None                                # CFINV / XAFLAG / AXFLAG
    if insn & 0xFFE07C10 == 0xBA000400:
        return 'flagm!', None                                # RMIF
    if insn & 0xFFFFBC1F == 0x3A00080D:
        return 'flagm!', None                                # SETF8 / SETF16
    if insn & 0xFFBE7C00 == 0x1E284000:
        return 'frint32/64!', None                           # FRINT32Z/X, FRINT64Z/X (scalar)
    if insn == 0xD50330FF:
        return 'sb', ISB
    return None, None


# ------------------------------------------------------------------------------------------------
# Mach-O walking
# ------------------------------------------------------------------------------------------------

MH_MAGIC_64 = 0xFEEDFACF
FAT_MAGIC = 0xCAFEBABE
FAT_MAGIC_64 = 0xCAFEBABF
LC_SEGMENT_64 = 0x19
LC_FILESET_ENTRY = 0x80000035
S_ATTR_PURE_INSTRUCTIONS = 0x80000000
S_ATTR_SOME_INSTRUCTIONS = 0x00000400
CPU_TYPE_ARM64 = 0x0100000C


def code_ranges(data, base=0, seen=None):
    """Yield (file_offset, size, name) for every instruction section in the Mach-O at `base`."""
    seen = set() if seen is None else seen
    if base in seen:
        return
    seen.add(base)
    magic = struct.unpack_from('>I', data, base)[0]
    if magic in (FAT_MAGIC, FAT_MAGIC_64):
        count = struct.unpack_from('>I', data, base + 4)[0]
        for i in range(count):
            if magic == FAT_MAGIC:
                cputype, _, offset, _, _ = struct.unpack_from('>iiIII', data, base + 8 + i * 20)
            else:
                cputype, _, offset, _, _, _ = struct.unpack_from('>iiQQII', data, base + 8 + i * 32)
            if cputype & 0xFFFFFFFF == CPU_TYPE_ARM64:
                yield from code_ranges(data, base + offset, seen)
        return
    magic, cputype, _, filetype, ncmds, _, _, _ = struct.unpack_from('<IiiIIIII', data, base)
    if magic != MH_MAGIC_64:
        raise ValueError(f'not a 64-bit Mach-O at 0x{base:x}')
    if cputype & 0xFFFFFFFF != CPU_TYPE_ARM64:
        return
    cursor = base + 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', data, cursor)
        if cmd == LC_SEGMENT_64:
            segname = data[cursor + 8:cursor + 24].rstrip(b'\0').decode(errors='replace')
            nsects = struct.unpack_from('<I', data, cursor + 64)[0]
            for s in range(nsects):
                sect = cursor + 72 + s * 80
                sectname = data[sect:sect + 16].rstrip(b'\0').decode(errors='replace')
                _, size, offset, _, _, _, flags = struct.unpack_from('<QQIIIII', data, sect + 32)
                if flags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS) and size and offset:
                    # In a fileset, section offsets are relative to the whole file, not the entry.
                    start = offset if filetype == 0xC or base == 0 else base + offset
                    yield start, size, f'{segname},{sectname}'
        elif cmd == LC_FILESET_ENTRY:
            _, fileoff = struct.unpack_from('<QQ', data, cursor + 8)
            yield from code_ranges(data, fileoff, seen)
        cursor += cmdsize


def patch(data, ranges, kernel=False, apply=True):
    stats, todo = Counter(), Counter()
    for start, size, _ in ranges:
        end = min(start + size, len(data)) & ~3
        for off in range(start & ~3, end, 4):
            insn = struct.unpack_from('<I', data, off)[0]
            kind, new = classify(insn, kernel)
            if kind is None:
                continue
            if new is None:
                todo[kind] += 1
            else:
                stats[kind] += 1
                if apply:
                    struct.pack_into('<I', data, off, new)
    return stats, todo


def parse_raw(specs):
    out = []
    for spec in specs:
        start, size = spec.split(':')
        out.append((int(start, 0), int(size, 0), 'raw'))
    return out


def report(name, stats, todo):
    print(f'{name}:')
    print(f'  rewritten 1:1   {sum(stats.values()):>9}  ' + ', '.join(f'{k}={v}' for k, v in sorted(stats.items())))
    print(f'  left for trap   {sum(todo.values()):>9}  ' + ', '.join(f'{k}={v}' for k, v in sorted(todo.items())))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    sc = sub.add_parser('scan')
    sc.add_argument('files', nargs='+')
    sc.add_argument('--kernel', action='store_true')
    sc.add_argument('--raw', action='append', default=[], metavar='START:SIZE')
    rw = sub.add_parser('rewrite')
    rw.add_argument('file')
    rw.add_argument('-o', '--output', required=True)
    rw.add_argument('--kernel', action='store_true', help='also rewrite PAC key system register accesses')
    rw.add_argument('--raw', action='append', default=[], metavar='START:SIZE')
    args = ap.parse_args(argv)

    files = args.files if args.cmd == 'scan' else [args.file]
    for name in files:
        with open(name, 'rb') as f:
            data = bytearray(f.read())
        ranges = parse_raw(args.raw) if args.raw else list(code_ranges(data))
        stats, todo = patch(data, ranges, args.kernel, apply=args.cmd == 'rewrite')
        report(name, stats, todo)
        if args.cmd == 'rewrite':
            with open(args.output, 'wb') as f:
                f.write(data)
            print(f'  wrote {args.output}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

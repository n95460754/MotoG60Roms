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
        MSR/MRS DIT, SSBS      -> NOP / MOV Xt, XZR   (ARMv8.4/8.5 PSTATE bits; timing only)
    left in place and reported (the kernel's trap emulator, kernel/a76emu, handles them):
        LDRAA with an offset that no plain LDR can encode, FJCVTZS, CFINV, RMIF, SETF8/16,
        AXFLAG/XAFLAG, FRINT32/64 (scalar), LDAPUR/STLUR with an offset, ERETAA/ERETAB.

Usage
-----
    pacfix.py scan    FILE [FILE...]            # count what would change, change nothing
    pacfix.py rewrite FILE -o OUT [--kernel]    # write a patched copy
    pacfix.py rewrite FILE -o OUT --raw 0x1000:0x4000   # patch a raw byte range (e.g. a dyld cache
                                                        # __text range you got from `ipsw dyld macho`)

Trampolines: what has no 1:1 ARMv8.2 form (LDAPUR/STLUR with an offset, LDRAA with a far offset) becomes
a branch to a small stub placed in zero padding of the executable segments (or in a section named
__pacfix_cave), which does the same work and branches back. Only what fits nowhere is left for a76emu.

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
DMB_ISH = 0xD5033BBF
DMB_ISHLD = 0xD50339BF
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

    # --- DIT (ARMv8.4) and SSBS (ARMv8.5) PSTATE bits: absent on Cortex-A76/A55, usable from EL0 too ----
    # Both only change timing/speculation, never results: writes become NOP, reads return 0 ("off").
    if insn & 0xFFFFFFE0 in (0xD51B42A0, 0xD51B42C0):                # MSR DIT/SSBS, Xt
        return 'dit/ssbs', NOP
    if insn & 0xFFFFFFE0 in (0xD53B42A0, 0xD53B42C0):                # MRS Xt, DIT/SSBS
        return 'dit/ssbs', 0xAA1F03E0 | rd                           # MOV Xt, XZR
    if insn & 0xFFFFF0FF in (0xD503405F, 0xD503403F):                # MSR DIT/SSBS, #imm
        return 'dit/ssbs', NOP

    # --- kernel only: Apple core registers and ARMv8.4 TLB maintenance ---------------------------
    if kernel:
        # S3_5_C15_* is Apple's implementation-defined register space (op1=5, CRn=15); Cortex-A76/A55 have
        # nothing there (UNDEFINED). Writes become NOP, reads 0. Found reachable: S3_5_C15_C2_6 in the kernel
        # and AppleARMWatchdogTimer.
        if insn & 0xFFDFF000 == 0xD51DF000:
            return 'apple-impdef-sysreg', (0xAA1F03E0 | rd) if insn & (1 << 21) else NOP
        # MSR ACTLR_EL1: the value is meant for Apple cores, and a hypervisor may trap it (HCR_EL2.TACR).
        if insn & 0xFFFFFFE0 == 0xD5181020:
            return 'actlr-write', NOP
        # TLBI ...OS (outer shareable) and TLBI range (FEAT_TLBIOS/TLBIRANGE, ARMv8.4) at EL1: UNDEFINED here.
        # OS -> the IS form of the same operation (the whole SoC is one inner-shareable domain); range ->
        # TLBI VMALLE1IS, a superset.
        if insn & 0xFFFFF000 == 0xD5088000:                  # SYS #0, C8, C<m>, #op2
            crm = (insn >> 8) & 0xF
            if crm == 1:
                return 'tlbi-os', (insn & ~0xF00) | 0x300
            if crm in (2, 5, 6):
                return 'tlbi-range', 0xD508831F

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
    # FEAT_SHA3 bitwise helpers (ARMv8.2 optional, absent on A76/A55), used without a CPU check by
    # EndpointSecurity, FairPlayIOKit and IO80211: a stub with plain NEON EOR/BIC (stub_for).
    if insn & 0xFFE08000 == 0xCE000000:
        return 'eor3!', None
    if insn & 0xFFE08000 == 0xCE200000:
        return 'bcax!', None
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


def walk(data, base=0, absolute=False, seen=None):
    """Yield ('sect', fileoff, size, name, vmaddr, flags) and ('seg', fileoff, filesize, vmaddr, initprot, name)
    for the Mach-O at `base`. `absolute`: section/segment offsets count from the start of the file (fileset
    entries) instead of from `base` (FAT slices)."""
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
                yield from walk(data, base + offset, False, seen)
        return
    magic, cputype, _, filetype, ncmds, _, _, _ = struct.unpack_from('<IiiIIIII', data, base)
    if magic != MH_MAGIC_64:
        raise ValueError(f'not a 64-bit Mach-O at 0x{base:x}')
    if cputype & 0xFFFFFFFF != CPU_TYPE_ARM64:
        return
    rel = 0 if absolute else base
    cursor = base + 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', data, cursor)
        if cmd == LC_SEGMENT_64:
            segname = data[cursor + 8:cursor + 24].rstrip(b'\0').decode(errors='replace')
            vmaddr, _, fileoff, filesize, _, initprot, nsects, _ = struct.unpack_from('<QQQQiiII', data, cursor + 24)
            if filesize:
                yield 'seg', rel + fileoff, filesize, vmaddr, initprot, segname
            for i in range(nsects):
                sect = cursor + 72 + i * 80
                sectname = data[sect:sect + 16].rstrip(b'\0').decode(errors='replace')
                addr, size, offset, _, _, _, flags = struct.unpack_from('<QQIIIII', data, sect + 32)
                if size and offset:
                    yield 'sect', rel + offset, size, f'{segname},{sectname}', addr, flags
        elif cmd == LC_FILESET_ENTRY:
            # Entries of an MH_FILESET (kernelcache): their offsets are relative to the whole file.
            _, fileoff = struct.unpack_from('<QQ', data, cursor + 8)
            yield from walk(data, fileoff, True, seen)
        cursor += cmdsize


def code_ranges(data, skipped=None):
    """(file_offset, size, name, vmaddr) for every instruction section, each once.

    A section flagged as code that overlaps sections NOT flagged as code is an umbrella, not code: the
    kernelcache's __PRELINK_TEXT,__text spans the prelinked kexts' headers, strings and constants. Bytes
    there that happen to look like PAC instructions must not be rewritten, so umbrellas are skipped
    (their names go to `skipped`)."""
    items = list(walk(data))
    sects = [i for i in items if i[0] == 'sect']
    # A __text section inside an executable segment is code even without the instruction attributes: XNU's
    # __KLD,__text (OSRuntimeSignStructorsInSegment, run by arm_init) has flags 0 and kept RETAB/PACIA, which
    # stopped XNU on hanoip (tests Q0/R1-R2).
    executable = [(i[3], i[3] + i[2]) for i in items if i[0] == 'seg' and i[4] & 4]
    is_code = [bool(i[5] & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS)) or
               (i[3].endswith(',__text') and any(a <= i[4] < b for a, b in executable)) for i in sects]
    others = sorted((i[1], i[1] + i[2]) for i, c in zip(sects, is_code) if not c)
    out = {}
    for item, c in zip(sects, is_code):
        if not c:
            continue
        a, b = item[1], item[1] + item[2]
        if any(x < b and a < y for x, y in others):
            if skipped is not None:
                skipped.append(f'{item[3]} @0x{a:x} +0x{item[2]:x}')
            continue
        out.setdefault(a, item[1:5])
    return sorted(out.values())


CAVE_SECTION = '__pacfix_cave'


def find_caves(data):
    """Free, zero-filled room for stubs: the padding of executable segments that no section covers, plus
    sections named __pacfix_cave. Returns [(fileoff, size, vmaddr)], 4-byte aligned."""
    items = list(walk(data))
    sections = sorted({(i[1], i[1] + i[2]) for i in items if i[0] == 'sect' and not i[3].endswith(CAVE_SECTION)})
    caves = set()
    for i in items:
        if i[0] == 'sect' and i[3].endswith(CAVE_SECTION):
            caves.add((i[1], i[1] + i[2], i[4] - i[1]))
        elif i[0] == 'seg' and i[4] & 4:                              # VM_PROT_EXECUTE
            start, end, delta = i[1], i[1] + i[2], i[3] - i[1]
            cursor = start
            for a, b in sections:
                if b <= cursor or a >= end:
                    continue
                if a > cursor:
                    caves.add((cursor, a, delta))
                cursor = max(cursor, b)
            if cursor < end:
                caves.add((cursor, end, delta))
    out = []
    for a, b, delta in sorted(caves):
        a = (a + 3) & ~3
        b = min(b, len(data)) & ~3
        if b - a >= 16 and not any(data[a:b]):
            out.append([a, b - a, a + delta])
    return out


def _is_vector_insn(word):
    """Advanced SIMD data processing (vector three-same, two-reg misc, by element, permute, copy...) or FEAT_SHA3."""
    return (word >> 24) in (0x0E, 0x2E, 0x4E, 0x6E, 0x0F, 0x2F, 0x4F, 0x6F, 0x5E, 0x7E, 0xCE)


def _among_vector_code(data, off, start, end):
    """A FEAT_SHA3 word is code when vector code surrounds it: nearby there is an Advanced
    SIMD instruction other than another FEAT_SHA3 word (3 words either side; 6 already matched a Libm table). In Libm's __text the same bit patterns occur inside
    constant tables, among words that decode as unrelated scalar loads, stores and branches."""
    for delta in (-12, -8, -4, 4, 8, 12):
        o = off + delta
        if start <= o < end:
            word = struct.unpack_from('<I', data, o)[0]
            if _is_vector_insn(word) and word >> 24 != 0xCE:
                return True
    return False


def patch(data, ranges, kernel=False, apply=True):
    """1:1 pass. Returns (stats, todo, far) where far lists (fileoff, vmaddr, insn, kind) left in place."""
    stats, todo, far = Counter(), Counter(), []
    for start, size, _, vmaddr in ranges:
        end = min(start + size, len(data)) & ~3
        for off in range(start & ~3, end, 4):
            insn = struct.unpack_from('<I', data, off)[0]
            kind, new = classify(insn, kernel)
            if kind is None:
                continue
            if kind in ('eor3!', 'bcax!') and not _among_vector_code(data, off, start & ~3, end):
                continue                                             # bytes of a table inside __text (Libm)
            if new is None:
                todo[kind] += 1
                far.append((off, vmaddr + (off - start), insn, kind))
            else:
                stats[kind] += 1
                if apply:
                    struct.pack_into('<I', data, off, new)
    return stats, todo, far


# ------------------------------------------------------------------------------------------------
# Trampolines: an instruction with no 1:1 ARMv8.2 equivalent becomes "B stub"; the stub does the same
# work with ARMv8.2 instructions and branches back. LDAPUR/STLUR stubs use no scratch register at all;
# the far-LDRAA stubs use only the destination (or, with writeback, the base) register.
# ------------------------------------------------------------------------------------------------

def enc_b(src, dst):
    delta = (dst - src) >> 2
    if not -(1 << 25) <= delta < (1 << 25) or (dst - src) & 3:
        return None
    return 0x14000000 | (delta & 0x3FFFFFF)


def enc_addsub(rd, rn, imm):
    """ADD/SUB (immediate), 64-bit; register 31 = SP. None if imm cannot be encoded."""
    op = 0x91000000 if imm >= 0 else 0xD1000000
    imm = abs(imm)
    if imm < 4096:
        return op | imm << 10 | rn << 5 | rd
    if imm % 4096 == 0 and imm // 4096 < 4096:
        return op | 1 << 22 | (imm // 4096) << 10 | rn << 5 | rd
    return None


def stub_for(insn):
    """ARMv8.2 instructions doing what `insn` does (without the final branch back), or None."""
    rn, rt = (insn >> 5) & 31, insn & 31
    if insn & 0x3F200C00 == 0x19000000:                              # LDAPUR*/STLUR* (FEAT_LRCPC2)
        # LDUR/STUR share every field with LDAPUR/STLUR (size, opc, imm9, Rn, Rt); only bits 29:24 differ.
        # A barrier restores the ordering: acquire = load then DMB ISHLD; release = DMB ISH, store,
        # DMB ISH (also orders it before a later LDAR, as STLUR does). No register is used as scratch,
        # so SP, XZR and Rn == Rt need no special case.
        size, opc = insn >> 30, (insn >> 22) & 3
        if (opc == 2 and size == 3) or (opc == 3 and size >= 2):
            return None                                              # unallocated in LDAPUR's space
        plain = (insn & ~0x3F000000) | 0x38000000                    # STUR/LDUR/LDURS*
        if opc == 0:
            return [DMB_ISH, plain, DMB_ISH]
        return [plain, DMB_ISHLD]
    if insn & 0xFF200400 == 0xF8200400:                              # LDRAA/LDRAB, far offset
        s, imm9, wb = (insn >> 22) & 1, (insn >> 12) & 0x1FF, (insn >> 11) & 1
        offset = _sext(s << 9 | imm9, 10) * 8
        if wb:
            if rn == rt and rn != 31:
                return None
            return [enc_addsub(rn, rn, offset), 0xF9400000 | rn << 5 | rt]          # ADD Xn; LDR Xt,[Xn]
        if rt == 31:
            return None
        return [enc_addsub(rt, rn, offset), 0xF9400000 | rt << 5 | rt]              # ADD Xt; LDR Xt,[Xt]
    if insn & 0xFFC08000 in (0xCE000000, 0xCE200000):                # EOR3 / BCAX Vd.16B, Vn, Vm, Va
        vd, vn, vm, va = insn & 31, (insn >> 5) & 31, (insn >> 16) & 31, (insn >> 10) & 31
        # A scratch vector register that is none of the operands, saved below SP (arm64 has no red zone; the
        # pre-index store moves SP first, so an interrupt in between cannot overwrite the slot).
        vt = next(r for r in range(31, -1, -1) if r not in (vd, vn, vm, va))
        if insn & 0x00200000:                                        # BCAX: d = n ^ (m & ~a)
            work = [0x4E601C00 | va << 16 | vm << 5 | vt,              # BIC  Vt.16B, Vm.16B, Va.16B
                    0x6E201C00 | vt << 16 | vn << 5 | vd]              # EOR  Vd.16B, Vn.16B, Vt.16B
        else:                                                        # EOR3: d = n ^ m ^ a
            work = [0x6E201C00 | vm << 16 | vn << 5 | vt,              # EOR  Vt.16B, Vn.16B, Vm.16B
                    0x6E201C00 | va << 16 | vt << 5 | vd]              # EOR  Vd.16B, Vt.16B, Va.16B
        return [0x3C9F0FE0 | vt] + work + [0x3CC107E0 | vt]          # STR Qt,[SP,#-16]! ... LDR Qt,[SP],#16
    return None


def place_trampolines(data, far, caves, apply=True):
    """Returns (placed Counter, still Counter, bytes used)."""
    placed, still, used = Counter(), Counter(), 0
    caves = sorted(caves, key=lambda c: c[2])
    for off, vm, insn, kind in far:
        words = stub_for(insn)
        if words is None or None in words:
            still[kind] += 1
            continue
        need = 4 * (len(words) + 1)
        best = None
        for cave in caves:
            if cave[1] >= need and enc_b(vm, cave[2]) is not None and enc_b(cave[2] + need - 4, vm + 4) is not None:
                if best is None or abs(cave[2] - vm) < abs(best[2] - vm):
                    best = cave
        if best is None:
            still[kind] += 1
            continue
        stub_off, stub_vm = best[0], best[2]
        words = words + [enc_b(stub_vm + 4 * len(words), vm + 4)]
        if apply:
            for i, w in enumerate(words):
                struct.pack_into('<I', data, stub_off + 4 * i, w)
            struct.pack_into('<I', data, off, enc_b(vm, stub_vm))
        best[0] += need
        best[1] -= need
        best[2] += need
        used += need
        placed[kind] += 1
    return placed, still, used


def parse_raw(specs):
    out = []
    for spec in specs:
        start, size = spec.split(':')
        out.append((int(start, 0), int(size, 0), 'raw', int(start, 0)))
    return out


def _line(label, counter):
    return f'  {label:<16}{sum(counter.values()):>9}  ' + ', '.join(f'{k}={v}' for k, v in sorted(counter.items()))


def report(name, stats, placed, still, used, cave_bytes):
    print(f'{name}:')
    print(_line('rewritten 1:1', stats))
    print(_line('trampolines', placed) + (f'  ({used} of {cave_bytes} cave bytes)' if placed else ''))
    print(_line('left for trap', still))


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
        apply = args.cmd == 'rewrite'
        skipped = []
        ranges = parse_raw(args.raw) if args.raw else code_ranges(data, skipped)
        for name_ in skipped:
            print(f'  skipped umbrella section (overlaps data): {name_}')
        stats, todo, far = patch(data, ranges, args.kernel, apply)
        caves = [] if args.raw else find_caves(data)
        cave_bytes = sum(c[1] for c in caves)
        placed, still, used = place_trampolines(data, far, caves, apply)
        report(name, stats, placed, still, used, cave_bytes)
        if args.cmd == 'rewrite':
            with open(args.output, 'wb') as f:
                f.write(data)
            print(f'  wrote {args.output}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

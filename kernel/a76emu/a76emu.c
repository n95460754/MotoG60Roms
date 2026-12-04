/* SPDX-License-Identifier: GPL-3.0-or-later */
/* a76emu: see a76emu.h. Instruction semantics follow the Arm ARM pseudocode (DDI 0487). */
#include "a76emu.h"

#define FPSR_IOC (1u << 0)
#define FPSR_IXC (1u << 4)

#define N_BIT (1u << 31)
#define Z_BIT (1u << 30)
#define C_BIT (1u << 29)
#define V_BIT (1u << 28)

/* Register 31 is either SP or XZR depending on the operand. */
static uint64_t rd_x(const struct a76emu_state *s, unsigned n, int sp)
{
	return n == 31 ? (sp ? s->sp : 0) : s->x[n];
}

static void wr_x(struct a76emu_state *s, unsigned n, int sp, uint64_t value)
{
	if (n != 31)
		s->x[n] = value;
	else if (sp)
		s->sp = value;
}

static int64_t sext(uint64_t value, unsigned bits)
{
	uint64_t sign = 1ull << (bits - 1);
	return (int64_t)((value ^ sign) - sign);
}

static int mem_read(const struct a76emu_mem *m, uint64_t addr, uint64_t *out, unsigned size)
{
	uint8_t buf[8];
	uint64_t value = 0;
	unsigned i;

	if (!m || !m->read || m->read(m->ctx, addr, buf, size))
		return -1;
	for (i = 0; i < size; i++)
		value |= (uint64_t)buf[i] << (8 * i);
	*out = value;
	return 0;
}

static int mem_write(const struct a76emu_mem *m, uint64_t addr, uint64_t value, unsigned size)
{
	uint8_t buf[8];
	unsigned i;

	if (!m || !m->write)
		return -1;
	for (i = 0; i < size; i++)
		buf[i] = (uint8_t)(value >> (8 * i));
	return m->write(m->ctx, addr, buf, size) ? -1 : 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* FJCVTZS: double -> int32 the JavaScript way (truncate, wrap modulo 2^32), Z = exact and in range. */

uint32_t a76emu_fjcvtzs(uint64_t bits, int *z, uint32_t *fpsr)
{
	unsigned sign = (unsigned)(bits >> 63);
	int exp = (int)((bits >> 52) & 0x7FF);
	uint64_t frac = bits & ((1ull << 52) - 1);
	uint64_t sig, ipart;
	uint32_t result;
	int inexact = 0, overflow = 0;
	int e;

	if (exp == 0x7FF) {                     /* Inf or NaN */
		*fpsr |= FPSR_IOC;
		*z = 0;
		return 0;
	}
	if (exp == 0 && frac == 0) {            /* +0 exact; -0 clears Z */
		*z = !sign;
		return 0;
	}
	e = exp ? exp - 1023 : -1022;
	sig = exp ? frac | (1ull << 52) : frac;
	if (e < 0) {                            /* 0 < |x| < 1 */
		ipart = 0;
		inexact = 1;
	} else if (e < 52) {
		ipart = sig >> (52 - e);
		inexact = (sig & ((1ull << (52 - e)) - 1)) != 0;
	} else {
		ipart = (e - 52 < 64) ? sig << (e - 52) : 0;   /* only the low 64 bits matter */
	}
	/* In range of int32: |x| < 2^31, or x == -2^31 exactly. */
	if (e > 31 || (e == 31 && !(sign && sig == (1ull << 52) && !inexact)))
		overflow = 1;
	result = (uint32_t)ipart;
	if (sign)
		result = (uint32_t)(0u - result);
	if (overflow)
		*fpsr |= FPSR_IOC;
	else if (inexact)
		*fpsr |= FPSR_IXC;
	*z = !(inexact || overflow);
	return result;
}

/* ---------------------------------------------------------------------------------------------- */
/* FRINT32Z/X, FRINT64Z/X on a float (dbl = 0) or double (dbl = 1), integer arithmetic only. */

uint64_t a76emu_frint(uint64_t bits, int dbl, int intsize, int mode, uint32_t *fpsr)
{
	const int mbits = dbl ? 52 : 23, ebits = dbl ? 11 : 8;
	const int bias = (1 << (ebits - 1)) - 1;
	const uint64_t signbit = 1ull << (mbits + ebits);
	const uint64_t mmask = (1ull << mbits) - 1;
	/* -2^(intsize-1) in the destination format: the answer for NaN, Inf and out-of-range values. */
	const uint64_t most_negative = signbit | (uint64_t)(bias + intsize - 1) << mbits;
	uint64_t sign = bits & signbit, mag = bits & (signbit - 1), result;
	int exp = (int)(mag >> mbits), e, inexact = 0;

	if (exp == (1 << ebits) - 1) {         /* Inf or NaN */
		*fpsr |= FPSR_IOC;
		return most_negative;
	}
	if (mag == 0)
		return bits;
	e = exp ? exp - bias : 1 - bias;
	if (e >= mbits) {
		result = bits;                       /* already an integer */
	} else if (e < 0) {                      /* 0 < |x| < 1 */
		int up;
		inexact = 1;
		switch (mode) {
		case A76EMU_RN: up = (e == -1) && (mag & mmask) != 0; break;   /* > 0.5; 0.5 ties to 0 */
		case A76EMU_RP: up = !sign; break;
		case A76EMU_RM: up = sign != 0; break;
		default:        up = 0; break;
		}
		result = sign | (up ? (uint64_t)bias << mbits : 0);
	} else {
		unsigned fracbits = (unsigned)(mbits - e);
		uint64_t fmask = (1ull << fracbits) - 1;
		uint64_t frac = mag & fmask;
		uint64_t sig = exp ? (mag & mmask) | (1ull << mbits) : (mag & mmask);
		uint64_t half = 1ull << (fracbits - 1);
		int up;
		inexact = frac != 0;
		switch (mode) {
		case A76EMU_RN: up = frac > half || (frac == half && ((sig >> fracbits) & 1)); break;
		case A76EMU_RP: up = !sign && frac; break;
		case A76EMU_RM: up = sign && frac; break;
		default:        up = 0; break;
		}
		/* Adding one unit to the integer part may carry into the exponent: that is correct. */
		result = sign | ((mag & ~fmask) + (up ? (1ull << fracbits) : 0));
	}
	/* Range check of the rounded value: |r| < 2^(intsize-1) or r == -2^(intsize-1). */
	{
		uint64_t rmag = result & (signbit - 1);
		int rexp = (int)(rmag >> mbits);
		if (rmag && rexp - bias >= intsize - 1 && !(sign && rmag == ((uint64_t)(bias + intsize - 1) << mbits))) {
			*fpsr |= FPSR_IOC;
			return most_negative;
		}
	}
	if (inexact)
		*fpsr |= FPSR_IXC;
	return result;
}

/* ---------------------------------------------------------------------------------------------- */

int a76emu_step(struct a76emu_state *s, uint32_t insn, const struct a76emu_mem *m, int from_kernel)
{
	const unsigned rn = (insn >> 5) & 31, rd = insn & 31;
	uint64_t next = s->pc + 4;

	/* RETAA / RETAB */
	if (insn == 0xD65F0BFF || insn == 0xD65F0FFF) {
		s->pc = s->x[30];
		return A76EMU_HANDLED;
	}
	/* BRAAZ/BRABZ, BLRAAZ/BLRABZ, BRAA/BRAB, BLRAA/BLRAB: plain branches to Xn. */
	if ((insn & 0xFFFFF81F) == 0xD61F081F || (insn & 0xFFFFF800) == 0xD71F0800) {
		s->pc = rd_x(s, rn, 0);
		return A76EMU_HANDLED;
	}
	if ((insn & 0xFFFFF81F) == 0xD63F081F || (insn & 0xFFFFF800) == 0xD73F0800) {
		uint64_t target = rd_x(s, rn, 0);
		s->x[30] = next;
		s->pc = target;
		return A76EMU_HANDLED;
	}
	/* PACIA..AUTDZB, XPACI, XPACD: identity on unsigned pointers. */
	if ((insn & 0xFFFFC000) == 0xDAC10000 || (insn & 0xFFFFFBE0) == 0xDAC143E0) {
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* PACGA: the generic "signature" is always 0. */
	if ((insn & 0xFFE0FC00) == 0x9AC03000) {
		wr_x(s, rd, 0, 0);
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* LDRAA / LDRAB: a plain 64-bit load (optionally pre-indexed). */
	if ((insn & 0xFF200400) == 0xF8200400) {
		int64_t offset = sext(((insn >> 22) & 1) << 9 | ((insn >> 12) & 0x1FF), 10) * 8;
		uint64_t addr = rd_x(s, rn, 1) + (uint64_t)offset, value;
		if (mem_read(m, addr, &value, 8))
			return A76EMU_FAULT;
		if ((insn >> 11) & 1)
			wr_x(s, rn, 1, addr);
		wr_x(s, rd, 0, value);
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* MSR/MRS AP{IA,IB,DA,DB,GA}Key{Lo,Hi}_EL1: EL1 only. Writes are dropped, reads return 0. */
	if ((insn & 0xFFDFF000) == 0xD5182000) {
		unsigned crm = (insn >> 8) & 0xF, op2 = (insn >> 5) & 7;
		if (from_kernel && (crm == 1 || crm == 2 || (crm == 3 && op2 < 2))) {
			if (insn & (1u << 21))
				wr_x(s, rd, 0, 0);
			s->pc = next;
			return A76EMU_HANDLED;
		}
		return A76EMU_NOT_HANDLED;
	}
	/* LDAPUR, STLUR and friends (FEAT_LRCPC2): size 011001 opc 0 imm9 00 Rn Rt */
	if ((insn & 0x3F200C00) == 0x19000000) {
		unsigned size = insn >> 30, opc = (insn >> 22) & 3, bytes = 1u << size;
		uint64_t addr = rd_x(s, rn, 1) + (uint64_t)sext((insn >> 12) & 0x1FF, 9), value;
		if (opc == 0) {
			if (m && m->barrier)
				m->barrier(m->ctx);                                  /* release */
			if (mem_write(m, addr, rd_x(s, rd, 0), bytes))
				return A76EMU_FAULT;
		} else {
			if ((opc == 2 && size == 3) || (opc == 3 && size >= 2))
				return A76EMU_NOT_HANDLED;                           /* unallocated */
			if (mem_read(m, addr, &value, bytes))
				return A76EMU_FAULT;
			if (m && m->barrier)
				m->barrier(m->ctx);                                  /* acquire */
			if (opc == 2)
				value = (uint64_t)sext(value, 8 * bytes);
			else if (opc == 3)
				value = (uint32_t)sext(value, 8 * bytes);
			wr_x(s, rd, 0, value);
		}
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* FJCVTZS Wd, Dn */
	if ((insn & 0xFFFFFC00) == 0x1E7E0000) {
		int z;
		uint32_t r = a76emu_fjcvtzs(s->v[rn][0], &z, &s->fpsr);
		wr_x(s, rd, 0, r);
		s->nzcv = z ? Z_BIT : 0;
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* CFINV, XAFLAG, AXFLAG */
	if (insn == 0xD500401F) {
		s->nzcv ^= C_BIT;
		s->pc = next;
		return A76EMU_HANDLED;
	}
	if (insn == 0xD500403F || insn == 0xD500405F) {
		unsigned z = !!(s->nzcv & Z_BIT), c = !!(s->nzcv & C_BIT), v = !!(s->nzcv & V_BIT);
		unsigned nn, nz, nc, nv;
		if (insn == 0xD500403F) {        /* XAFLAG */
			nn = !c && !z;
			nz = z && c;
			nc = c || z;
			nv = !c && z;
		} else {                         /* AXFLAG */
			nn = 0;
			nz = z || v;
			nc = c && !v;
			nv = 0;
		}
		s->nzcv = (s->nzcv & 0x0FFFFFFF) | nn << 31 | nz << 30 | nc << 29 | nv << 28;
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* RMIF Xn, #shift, #mask */
	if ((insn & 0xFFE07C10) == 0xBA000400) {
		unsigned shift = (insn >> 15) & 63, mask = insn & 15;
		uint64_t x = rd_x(s, rn, 0);
		uint64_t tmp = shift ? (x >> shift | x << (64 - shift)) : x;
		uint32_t flags = (uint32_t)(tmp & 15) << 28, keep = ~((uint32_t)mask << 28);
		s->nzcv = (s->nzcv & keep) | (flags & ~keep);
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* SETF8 / SETF16 Wn */
	if ((insn & 0xFFFFBC1F) == 0x3A00080D) {
		unsigned msb = (insn & (1u << 14)) ? 15 : 7;
		uint64_t w = rd_x(s, rn, 0);
		unsigned n = (w >> msb) & 1, z = (w & ((2ull << msb) - 1)) == 0, v = ((w >> (msb + 1)) ^ (w >> msb)) & 1;
		s->nzcv = (s->nzcv & (C_BIT | 0x0FFFFFFF)) | n << 31 | z << 30 | v << 28;
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* FRINT32Z/X, FRINT64Z/X (scalar): 0 0 0 11110 0 ftype 1 0100 op 10000 Rn Rd */
	if ((insn & 0xFFBE7C00) == 0x1E284000) {
		int dbl = (insn >> 22) & 1, intsize = (insn & (1u << 16)) ? 64 : 32;
		int mode = (insn & (1u << 15)) ? (int)((s->fpcr >> 22) & 3) : A76EMU_RZ;
		uint64_t in = dbl ? s->v[rn][0] : (s->v[rn][0] & 0xFFFFFFFFu);
		uint64_t out = a76emu_frint(in, dbl, intsize, mode, &s->fpsr);
		s->v[rd][0] = out;
		s->v[rd][1] = 0;
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* MSR/MRS DIT and SSBS (register and immediate forms): timing/speculation controls this CPU lacks.
	 * Writes are dropped, reads return 0 ("off"); results of the program do not change. */
	if ((insn & 0xFFFFFFE0) == 0xD51B42A0 || (insn & 0xFFFFFFE0) == 0xD51B42C0 ||
	    (insn & 0xFFFFF0FF) == 0xD503405F || (insn & 0xFFFFF0FF) == 0xD503403F) {
		s->pc = next;
		return A76EMU_HANDLED;
	}
	if ((insn & 0xFFFFFFE0) == 0xD53B42A0 || (insn & 0xFFFFFFE0) == 0xD53B42C0) {
		wr_x(s, rd, 0, 0);
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* SB: a speculation barrier; the trap itself already serializes. */
	if (insn == 0xD50330FF) {
		s->pc = next;
		return A76EMU_HANDLED;
	}
	/* ERETAA/ERETAB and everything else: not ours. */
	return A76EMU_NOT_HANDLED;
}

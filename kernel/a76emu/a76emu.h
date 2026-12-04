/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * a76emu: emulate the arm64e / ARMv8.3-8.5 instructions that the Moto G60's Cortex-A76/A55 (ARMv8.2)
 * do not have, from XNU's "undefined instruction" exception path (ESR_EL1.EC == 0).
 *
 * tools/pacfix rewrites the common cases ahead of time (1:1, no trap). What is left for this file:
 *   - every PAC instruction pacfix could not rewrite (LDRAA with a far offset, code pacfix never saw:
 *     JIT output, binaries downloaded after the image was built...);
 *   - FJCVTZS (JavaScriptCore), CFINV/RMIF/SETF8/SETF16/AXFLAG/XAFLAG, scalar FRINT32/64,
 *     LDAPUR/STLUR family (FEAT_LRCPC2), SB.
 *
 * Pointers are never signed on this phone, so "sign" and "authenticate" are the identity and every
 * authenticated branch or load is a plain one. PACGA always yields 0 (pacfix does the same).
 *
 * The code is integer-only (no FP/SIMD in the kernel trap path) and has no XNU dependency: the kernel
 * glue (see INTEGRATION.md) copies the trapped thread's state in and out and supplies memory access.
 */
#ifndef A76EMU_H
#define A76EMU_H

#include <stdint.h>

#define A76EMU_NOT_HANDLED 0  /* not ours: deliver SIGILL / panic as before */
#define A76EMU_HANDLED     1  /* done: state updated, pc advanced or branched */
#define A76EMU_FAULT      -1  /* a memory access failed: deliver SIGSEGV/SIGBUS at state->pc */

struct a76emu_state {
	uint64_t x[31];        /* x0..x30 */
	uint64_t sp;
	uint64_t pc;           /* address of the trapping instruction */
	uint32_t nzcv;         /* PSTATE.NZCV in bits 31..28, as in SPSR */
	uint32_t fpcr, fpsr;
	uint64_t v[32][2];     /* SIMD/FP registers: [0] = low 64 bits, [1] = high 64 bits */
};

struct a76emu_mem {
	/* Return 0 on success. `size` is 1, 2, 4 or 8. Addresses are the thread's own (user or kernel). */
	int (*read)(void *ctx, uint64_t addr, void *buf, unsigned size);
	int (*write)(void *ctx, uint64_t addr, const void *buf, unsigned size);
	/* Optional: called after an acquire load and before a release store (a "dmb ish" in the glue). */
	void (*barrier)(void *ctx);
	void *ctx;
};

/*
 * Emulate `insn` (the 32-bit word at state->pc). `from_kernel` allows the PAC key system registers,
 * which are EL1 only. Returns A76EMU_*.
 */
int a76emu_step(struct a76emu_state *state, uint32_t insn, const struct a76emu_mem *mem, int from_kernel);

/* Exposed for tests. */
uint32_t a76emu_fjcvtzs(uint64_t dbits, int *z, uint32_t *fpsr);
uint64_t a76emu_frint(uint64_t bits, int dbl, int intsize, int mode, uint32_t *fpsr);

#define A76EMU_RN 0
#define A76EMU_RP 1
#define A76EMU_RM 2
#define A76EMU_RZ 3

#endif

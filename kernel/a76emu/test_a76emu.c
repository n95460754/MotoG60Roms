/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host tests for a76emu (run on any 64-bit machine):  make -C kernel/a76emu test
 * The FP conversions are checked against the host's own IEEE arithmetic on ~1.5 million inputs.
 */
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a76emu.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; if (failures < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint64_t dbits(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }
static double bitsd(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
static uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static float bitsf(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint64_t next_rand(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

/* ---- memory for loads/stores ---- */
static uint8_t ram[4096];
#define RAM_BASE 0x100000ull
static int rd_cb(void *c, uint64_t a, void *b, unsigned n) { (void)c; if (a < RAM_BASE || a + n > RAM_BASE + sizeof ram) return -1; memcpy(b, ram + (a - RAM_BASE), n); return 0; }
static int wr_cb(void *c, uint64_t a, const void *b, unsigned n) { (void)c; if (a < RAM_BASE || a + n > RAM_BASE + sizeof ram) return -1; memcpy(ram + (a - RAM_BASE), b, n); return 0; }
static const struct a76emu_mem MEM = { rd_cb, wr_cb, NULL, NULL };

static void reset(struct a76emu_state *s) { memset(s, 0, sizeof *s); s->pc = 0x4000; s->sp = RAM_BASE + 2048; }

static void test_branches(void)
{
	struct a76emu_state s;
	reset(&s); s.x[30] = 0x1234;
	CHECK(a76emu_step(&s, 0xD65F0FFF, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x1234, "retab");
	reset(&s); s.x[1] = 0x8888;
	CHECK(a76emu_step(&s, 0xD71F0822, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x8888, "braa x1, x2");
	reset(&s); s.x[6] = 0x7770;
	CHECK(a76emu_step(&s, 0xD73F08C7, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x7770 && s.x[30] == 0x4004, "blraa x6, x7");
	reset(&s); s.x[10] = 0x5550;
	CHECK(a76emu_step(&s, 0xD63F095F, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x5550 && s.x[30] == 0x4004, "blraaz x10");
	reset(&s); s.x[30] = 0x9990; /* blraaz x30: target read before LR is written */
	CHECK(a76emu_step(&s, 0xD63F0BDF, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x9990 && s.x[30] == 0x4004, "blraaz x30");
	reset(&s); s.x[1] = 42;
	CHECK(a76emu_step(&s, 0xDAC10041, &MEM, 0) == A76EMU_HANDLED && s.x[1] == 42 && s.pc == 0x4004, "pacia x1, x2");
	reset(&s); s.x[6] = 99;
	CHECK(a76emu_step(&s, 0x9AC33046 | 0 , &MEM, 0) == A76EMU_HANDLED && s.x[6] == 0, "pacga x6");
	reset(&s);
	CHECK(a76emu_step(&s, 0xD69F0BFF, &MEM, 1) == A76EMU_NOT_HANDLED, "eretaa is not ours");
	CHECK(a76emu_step(&s, 0x8B020020, &MEM, 0) == A76EMU_NOT_HANDLED, "add is not ours");
}

static void test_loads(void)
{
	struct a76emu_state s;
	uint64_t v = 0x1122334455667788ull, w;
	reset(&s); s.x[2] = RAM_BASE + 64;
	memcpy(ram + 64 + 16, &v, 8);
	CHECK(a76emu_step(&s, 0xF8202441, &MEM, 0) == A76EMU_HANDLED && s.x[1] == v && s.x[2] == RAM_BASE + 64, "ldraa x1,[x2,#16]");
	reset(&s); s.x[2] = RAM_BASE + 64;   /* #-4096 lands below our RAM window => fault */
	CHECK(a76emu_step(&s, 0xF8600441, &MEM, 0) == A76EMU_FAULT, "ldraa fault");
	reset(&s); s.x[2] = RAM_BASE + 64;
	CHECK(a76emu_step(&s, 0xF8202C41, &MEM, 0) == A76EMU_HANDLED && s.x[1] == v && s.x[2] == RAM_BASE + 80, "ldraa x1,[x2,#16]!");
	/* ldapur x1, [x2, #-8] */
	reset(&s); s.x[2] = RAM_BASE + 72; memcpy(ram + 64, &v, 8);
	CHECK(a76emu_step(&s, 0xD95F8041, &MEM, 0) == A76EMU_HANDLED && s.x[1] == v, "ldapur");
	/* ldapursb x5, [x6]  (byte 0x88 -> sign-extended) */
	reset(&s); s.x[6] = RAM_BASE + 64;
	CHECK(a76emu_step(&s, 0x198000C5, &MEM, 0) == A76EMU_HANDLED && s.x[5] == 0xFFFFFFFFFFFFFF88ull, "ldapursb x");
	/* ldapursh w7, [sp, #2] -> 32-bit sign extension, upper half zero */
	reset(&s); s.sp = RAM_BASE + 1998; ram[2000] = 0x00; ram[2001] = 0x80;
	CHECK(a76emu_step(&s, 0x59C023E7, &MEM, 0) == A76EMU_HANDLED && s.x[7] == 0xFFFF8000ull, "ldapursh w");
	/* stlur w3, [x4, #255] */
	reset(&s); s.x[3] = 0xAABBCCDDEEFF0011ull; s.x[4] = RAM_BASE + 1000;
	CHECK(a76emu_step(&s, 0x990FF083, &MEM, 0) == A76EMU_HANDLED, "stlur w3");
	memcpy(&w, ram + 1255, 8);
	CHECK((uint32_t)w == 0xEEFF0011u, "stlur stored %llx", (unsigned long long)w);
	/* PAC key sysregs only from the kernel */
	reset(&s); s.x[2] = 5;
	CHECK(a76emu_step(&s, 0xD5382322, &MEM, 0) == A76EMU_NOT_HANDLED, "mrs APGAKeyHi from user");
	CHECK(a76emu_step(&s, 0xD5382322, &MEM, 1) == A76EMU_HANDLED && s.x[2] == 0, "mrs APGAKeyHi from kernel");
}

static void test_dit_ssbs(void)
{
	struct a76emu_state s;
	reset(&s); s.x[3] = 77;
	CHECK(a76emu_step(&s, 0xD51B42A2, &MEM, 0) == A76EMU_HANDLED && s.pc == 0x4004, "msr DIT, x2");
	CHECK(a76emu_step(&s, 0xD53B42A3, &MEM, 0) == A76EMU_HANDLED && s.x[3] == 0, "mrs x3, DIT");
	CHECK(a76emu_step(&s, 0xD503415F, &MEM, 0) == A76EMU_HANDLED, "msr DIT, #1");
	CHECK(a76emu_step(&s, 0xD503403F, &MEM, 0) == A76EMU_HANDLED, "msr SSBS, #0");
	reset(&s); s.nzcv = 1u << 29;   /* XAFLAG (op1 0) must still be XAFLAG, not SSBS */
	a76emu_step(&s, 0xD500403F, &MEM, 0);
	CHECK(s.nzcv == ((1u << 29)), "xaflag after dit/ssbs rules %x", s.nzcv);
}

static void test_flags(void)
{
	struct a76emu_state s;
	reset(&s); s.nzcv = 0;
	a76emu_step(&s, 0xD500401F, &MEM, 0); CHECK(s.nzcv == (1u << 29), "cfinv");
	/* rmif x1, #3, #2 : bit 1 of mask = C flag, from bit 1 of ROR(x1, 3) */
	reset(&s); s.x[1] = 0x10; /* ROR 3 -> 0x2: C=1 */
	a76emu_step(&s, 0xBA018422, &MEM, 0); CHECK(s.nzcv == (1u << 29), "rmif c=%x", s.nzcv);
	/* setf8 w2 with w2 = 0x80: N=1, Z=0, V = bit8^bit7 = 1 */
	reset(&s); s.x[2] = 0x80;
	a76emu_step(&s, 0x3A00084D, &MEM, 0); CHECK(s.nzcv == ((1u << 31) | (1u << 28)), "setf8 %x", s.nzcv);
	/* setf16 w3 with 0x10000: low 16 = 0 -> Z=1, V = bit16^bit15 = 1 */
	reset(&s); s.x[3] = 0x10000; s.nzcv = 1u << 29;
	a76emu_step(&s, 0x3A00486D, &MEM, 0); CHECK(s.nzcv == ((1u << 30) | (1u << 29) | (1u << 28)), "setf16 %x", s.nzcv);
	/* AXFLAG then XAFLAG on "unordered" (C=1, V=1): AXFLAG -> Z=1 C=0; XAFLAG -> N=0 Z=0 C=1 V=1 */
	reset(&s); s.nzcv = (1u << 29) | (1u << 28);
	a76emu_step(&s, 0xD500405F, &MEM, 0); CHECK(s.nzcv == (1u << 30), "axflag %x", s.nzcv);
	a76emu_step(&s, 0xD500403F, &MEM, 0); CHECK(s.nzcv == ((1u << 29) | (1u << 28)), "xaflag %x", s.nzcv);
}

/* ---- FJCVTZS against the host ---- */
static void ref_fjcvtzs(double d, uint32_t *r, int *z)
{
	double t, m;
	if (isnan(d) || isinf(d)) { *r = 0; *z = 0; return; }
	t = trunc(d);
	m = fmod(t, 4294967296.0);
	if (m < 0) m += 4294967296.0;
	*r = (uint32_t)m;
	*z = t == d && t >= -2147483648.0 && t <= 2147483647.0 && !(d == 0 && signbit(d));
}

static void check_fjcvtzs(double d)
{
	uint32_t r, rr, fpsr = 0;
	int z, rz;
	r = a76emu_fjcvtzs(dbits(d), &z, &fpsr);
	ref_fjcvtzs(d, &rr, &rz);
	CHECK(r == rr && z == rz, "fjcvtzs(%a) = %08x z%d, want %08x z%d", d, r, z, rr, rz);
}

static void test_fjcvtzs(void)
{
	static const double edge[] = { 0.0, -0.0, 0.5, -0.5, 1.0, -1.0, 2147483647.0, 2147483647.5, 2147483648.0,
		-2147483648.0, -2147483648.5, -2147483649.0, 4294967296.0, 4294967297.0, -4294967297.0, 1e300, -1e300,
		4503599627370496.0, 9007199254740993.0, 1.8446744073709552e19, 3.6893488147419103e19, 5e-324, -5e-324 };
	unsigned i;
	for (i = 0; i < sizeof edge / sizeof edge[0]; i++)
		check_fjcvtzs(edge[i]);
	check_fjcvtzs(bitsd(0x7FF0000000000000ull));
	check_fjcvtzs(bitsd(0x7FF8000000000001ull));
	for (i = 0; i < 500000; i++) {
		uint64_t b = next_rand();
		/* bias exponents towards the interesting range [-4, 100] */
		if (i & 1)
			b = (b & 0x800FFFFFFFFFFFFFull) | (uint64_t)(1019 + (next_rand() % 105)) << 52;
		check_fjcvtzs(bitsd(b));
	}
}

/* ---- FRINT32/64 against the host ---- */
static const int host_mode[4] = { FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO };

static void check_frint_d(double d, int intsize, int mode)
{
	uint32_t fpsr = 0;
	uint64_t got = a76emu_frint(dbits(d), 1, intsize, mode, &fpsr), want;
	double lim = ldexp(1.0, intsize - 1), r;
	{
		volatile double vd = d, vr;   /* volatile: keep the libm call between the two fesetround() */
		fesetround(host_mode[mode]);
		vr = nearbyint(vd);
		fesetround(FE_TONEAREST);
		r = vr;
	}
	if (isnan(d) || isinf(d) || r >= lim || r < -lim)
		r = -lim;
	want = dbits(r);
	CHECK(got == want, "frint%d d(%a) mode %d = %a, want %a", intsize, d, mode, bitsd(got), r);
}

static void check_frint_f(float f, int intsize, int mode)
{
	uint32_t fpsr = 0;
	uint32_t got = (uint32_t)a76emu_frint(fbits(f), 0, intsize, mode, &fpsr), want;
	float lim = ldexpf(1.0f, intsize - 1), r;
	{
		volatile float vf = f, vr;
		fesetround(host_mode[mode]);
		vr = nearbyintf(vf);
		fesetround(FE_TONEAREST);
		r = vr;
	}
	if (isnan(f) || isinf(f) || r >= lim || r < -lim)
		r = -lim;
	want = fbits(r);
	CHECK(got == want, "frint%d f(%a) mode %d = %a, want %a", intsize, (double)f, mode, (double)bitsf(got), (double)r);
}

static void test_frint(void)
{
	static const double edge[] = { 0.0, -0.0, 0.5, -0.5, 1.5, 2.5, -2.5, 0.49999999999999994, 2147483647.4,
		2147483647.5, -2147483648.4, -2147483648.6, 2147483648.0, 9.2233720368547748e18, -9.2233720368547758e18,
		-9.2233720368547779e18, 1e300, 5e-324, -5e-324, 4503599627370495.5 };
	unsigned i;
	int mode, n;
	for (mode = 0; mode < 4; mode++)
		for (n = 32; n <= 64; n += 32) {
			for (i = 0; i < sizeof edge / sizeof edge[0]; i++) {
				check_frint_d(edge[i], n, mode);
				check_frint_f((float)edge[i], n, mode);
			}
			check_frint_d(bitsd(0x7FF8000000000000ull), n, mode);
			check_frint_f(bitsf(0xFF800000u), n, mode);
			for (i = 0; i < 60000; i++) {
				uint64_t b = next_rand();
				uint32_t fb = (uint32_t)next_rand();
				if (i & 1) {
					b = (b & 0x800FFFFFFFFFFFFFull) | (uint64_t)(1017 + (next_rand() % 70)) << 52;
					fb = (fb & 0x807FFFFFu) | (uint32_t)(121 + (next_rand() % 70)) << 23;
				}
				check_frint_d(bitsd(b), n, mode);
				check_frint_f(bitsf(fb), n, mode);
			}
		}
}

static void test_frint_insn(void)
{
	struct a76emu_state s;
	reset(&s);
	s.v[1][0] = fbits(-2.7f);                         /* frint32z s0, s1 */
	CHECK(a76emu_step(&s, 0x1E284020, &MEM, 0) == A76EMU_HANDLED && s.v[0][0] == fbits(-2.0f), "frint32z s0, s1");
	s.v[3][0] = dbits(2.5); s.fpcr = 0;                /* frint64x d2, d3, RN: 2.5 -> 2 */
	CHECK(a76emu_step(&s, 0x1E69C062, &MEM, 0) == A76EMU_HANDLED && s.v[2][0] == dbits(2.0), "frint64x d2, d3");
	s.v[1][0] = dbits(-1.5);                           /* fjcvtzs w0, d1 */
	CHECK(a76emu_step(&s, 0x1E7E0020, &MEM, 0) == A76EMU_HANDLED && s.x[0] == 0xFFFFFFFFu && s.nzcv == 0, "fjcvtzs w0, d1");
}

int main(void)
{
	test_branches();
	test_loads();
	test_flags();
	test_dit_ssbs();
	test_fjcvtzs();
	test_frint();
	test_frint_insn();
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("a76emu: all tests passed\n");
	return 0;
}

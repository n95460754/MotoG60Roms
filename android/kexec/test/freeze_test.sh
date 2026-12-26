#!/bin/bash
# hakios_smmu_freeze() of the kernel patch, taken out of the patched drivers/iommu/arm-smmu.c and run on this computer
# against made-up page tables: afterwards every page of the picture must lead to the splash memory, and nothing else lead
# anywhere. Usage: freeze_test.sh KERNEL_TREE
# or: freeze_test.sh module    the same for hakios_kexec.ko
set -eu
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if [ "$1" = module ]; then	# module/freeze.h, with what module/main.c and jump.S do around it
	cat "$(dirname "$0")/../module/freeze.h" - > "$T/freeze.inc" <<'C'
static int hakios_smmu_freeze(struct iommu_domain *d, unsigned long iova, size_t size, u64 to, u64 tables)
{
	static u8 out[FREEZE_SIZE + 65536] __attribute__((aligned(4096)));
	u64 was = readq_relaxed(regs + ARM_SMMU_CB_TTBR0);
	int r = freeze_tables(was, readl_relaxed(regs + ARM_SMMU_CB_TTBCR), iova, size, to, tables, out);

	(void)d;
	if (r)
		return r;
	for (size_t i = FREEZE_SIZE; i < sizeof(out); i++)
		if (out[i])
			return -EFAULT;
	memcpy(mem + tables, out, FREEZE_SIZE);
	writeq_relaxed((was & ~FREEZE_OA) | tables, regs + ARM_SMMU_CB_TTBR0);
	synced++, flushed++, on++;
	return 0;
}
C
else
	sed -n '/^#define FREEZE_OA/,/^}/p' "$1/drivers/iommu/arm-smmu.c" > "$T/freeze.inc"
fi
grep -q TTBR0 "$T/freeze.inc"
cat > "$T/t.c" <<'C'
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64, phys_addr_t;
typedef uint32_t u32;
typedef uint8_t u8;
#define __iomem
#define SZ_4K 4096UL
#define PAGE_SIZE 4096UL
#define BIT_ULL(n) (1ULL << (n))
#define GENMASK_ULL(h, l) ((~0ULL >> (63 - (h))) & (~0ULL << (l)))
#define HAKIOS_FREEZE_TABLES (16 * 4096)
#define ARM_SMMU_CTX_FMT_AARCH64 1
#define CBAR_TYPE_S2_TRANS 0
#define ARM_SMMU_CB_TTBR0 0x20
#define ARM_SMMU_CB_TTBCR 0x30
#define ARM_SMMU_CB_S1_TLBIALL 0x618
struct iommu_domain { int x; };
struct arm_smmu_device { int *pwr; };
struct arm_smmu_domain { struct iommu_domain d; struct arm_smmu_device *smmu; struct { int fmt, cbar, cbndx; } cfg; };
static uint8_t regs[4096], *mem;	/* mem: physical 0 up */
static int synced, flushed, on;
#define to_smmu_domain(d) ((struct arm_smmu_domain *)(d))
#define ARM_SMMU_CB(s, n) ((void)(s), (void)(n), regs)
#define phys_to_virt(p) ((void *)(mem + (p)))
#define readl_relaxed(a) (*(uint32_t *)(a))
#define readq_relaxed(a) (*(u64 *)(a))
#define writeq_relaxed(v, a) (*(u64 *)(a) = (v))
#define writel(v, a) (*(uint32_t *)(a) = (v))
static int arm_smmu_power_on(int *p) { (void)p; on++; return 0; }
static void arm_smmu_tlb_sync_context(void *c) { (void)c; synced++; }
static void __dma_flush_area(const void *p, size_t n) { (void)p; (void)n; flushed++; }
#include "freeze.inc"

static u64 walk(u64 va, u64 *leaf)	/* as the hardware does; ~0: a fault */
{
	u64 t = readq_relaxed(regs + ARM_SMMU_CB_TTBR0) & FREEZE_OA;

	for (int level = 1; level < 4; level++) {
		int shift = 39 - 9 * level;
		u64 e = ((u64 *)(mem + t))[va >> shift & 511];

		if (!(e & 1) || (level == 3 && !(e & 2)))
			return ~0ULL;
		if (level == 3 || !(e & 2)) {
			*leaf = e;
			return (e & FREEZE_OA & ~((1ULL << shift) - 1)) | (va & ((1ULL << shift) - 1));
		}
		t = e & FREEZE_OA;
	}
	return ~0ULL;
}
#define MEM (64UL << 20)
#define ATTR 0x0060000000000f41ULL	/* XN, nG, AF, SH, AttrIndx 0, a page or block */
static struct arm_smmu_device dev;
static struct arm_smmu_domain dom = { .smmu = &dev, .cfg = { 1, 1, 3 } };
static int bad, n;
static void ok(const char *w, int c) { printf("%s %s\n", c ? "ok  " : "FAIL", w); bad += !c; n++; }

static void old(u64 va, int block)	/* the tables Android made */
{
	u64 *l1 = (void *)(mem + 0x1000), *l2 = (void *)(mem + 0x2000), *l3 = (void *)(mem + 0x3000);

	memset(mem, 0, MEM);
	memset(regs, 0, sizeof(regs));
	*(u64 *)(regs + ARM_SMMU_CB_TTBR0) = 5ULL << 48 | 0x1000;
	*(uint32_t *)(regs + ARM_SMMU_CB_TTBCR) = 64 - 32;
	l1[va >> 30 & 511] = 0x2000 | 3;
	if (block) {
		l2[va >> 21 & 511] = 0x200000 | ATTR | BIT_ULL(52);
	} else {
		l2[va >> 21 & 511] = 0x3000 | 3;
		l3[va >> 12 & 511] = 0x7000 | ATTR | 2 | BIT_ULL(52);
	}
	synced = flushed = on = 0;
}

static void good(const char *w, u64 va, int block)
{
	size_t size = (1080UL * 4 * 2460 + 4095) & ~4095UL;
	u64 to = 0x1000000, tab = 0x26f0000, l = 0;
	int all = 1, none = 1, r;

	old(va, block);
	r = hakios_smmu_freeze(&dom.d, va, size, to, tab);
	for (size_t i = 0; i < size; i += 4096)
		all &= walk(va + i, &l) == to + i && (l & ~FREEZE_OA) == (ATTR | 2);
	for (u64 v = 0; v < 1ULL << 32; v += 4096)
		if (v < va || v >= va + size)
			none &= walk(v, &l) == ~0ULL;
	printf("%s: %d\n", w, r);
	ok("  taken, and every page leads to the splash memory with the old attributes", !r && all);
	ok("  nothing else is mapped", none);
	ok("  the ASID is kept, tables flushed, TLB emptied, powered once",
	   readq_relaxed(regs + ARM_SMMU_CB_TTBR0) >> 48 == 5 && synced == 1 && flushed == 1 && on == 1);
	r = 0;
	for (size_t i = tab + HAKIOS_FREEZE_TABLES; i < tab + HAKIOS_FREEZE_TABLES + 65536; i++)
		r |= mem[i];
	ok("  nothing written behind the tables", !r);
}

int main(void)
{
	u64 before;

	mem = aligned_alloc(4096, MEM);
	good("pages", 0x80000000, 0);
	good("pages, not aligned, over a 1 GB border", 0xbffff000, 0);
	good("blocks of 2 MB", 0xe0200000, 1);
	good("the end of 32 bits", 0x100000000 - ((1080UL * 4 * 2460 + 4095) & ~4095UL), 0);
	old(0x80000000, 0);
	before = readq_relaxed(regs + ARM_SMMU_CB_TTBR0);
	ok("a picture that is not mapped is refused, nothing changed",
	   hakios_smmu_freeze(&dom.d, 0x90000000, 0x1000, 0x1000000, 0x26f0000) == -ENOENT &&
	   readq_relaxed(regs + ARM_SMMU_CB_TTBR0) == before);
	ok("one that needs more tables than there is room for is refused, nothing changed",
	   hakios_smmu_freeze(&dom.d, 0x80000000, 40 << 20, 0x1000000, 0x26f0000) == -ENOSPC &&
	   readq_relaxed(regs + ARM_SMMU_CB_TTBR0) == before);
	ok("an odd address is refused", hakios_smmu_freeze(&dom.d, 0x80000100, 0x1000, 0x1000000, 0x26f0000) == -EINVAL);
	ok("one past the address space is refused",
	   hakios_smmu_freeze(&dom.d, 0xfffff000, 0x2000, 0x1000000, 0x26f0000) == -ERANGE);
	*(uint32_t *)(regs + ARM_SMMU_CB_TTBCR) |= 1 << 14;
	ok("tables of 64K are refused", hakios_smmu_freeze(&dom.d, 0x80000000, 0x1000, 0x1000000, 0x26f0000) == -ERANGE);
	printf("%d checks, %d failed\n", n, bad);
	return bad != 0;
}
C
cc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-value -Wno-unused-function -Wno-pointer-arith -I"$T" -o "$T/t" "$T/t.c"
"$T/t"

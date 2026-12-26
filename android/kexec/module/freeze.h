/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Page tables for the display's SMMU context: what it reads at iova..iova+size becomes the memory at to, and nothing else
 * is mapped. Made at out (FREEZE_SIZE bytes), to be used at the physical address tables. Tables of 4K, 3 levels (31 to 39
 * bits of address), as io-pgtable-arm.c writes them; the attributes are those of the picture that is shown now.
 */
#define FREEZE_SIZE	(16 * 4096UL)
#define FREEZE_OA	GENMASK_ULL(47, 12)
#define FREEZE_ENTRY(iova, level)	(((iova) >> (39 - 9 * (level))) & 511)

static int freeze_tables(u64 ttbr0, u32 ttbcr, unsigned long iova, size_t size, phys_addr_t to, phys_addr_t tables, void *out)
{
	u64 *old, *l1 = out, *l2, *l3, leaf, top, mid;
	phys_addr_t next = tables + SZ_4K;
	unsigned int bits = 64 - (ttbcr & 63);
	size_t at;

	if ((iova | size | to | tables) & (SZ_4K - 1) || PAGE_SIZE != SZ_4K || !size)
		return -EINVAL;
	if (bits < 31 || bits > 39 || ttbcr & (3 << 14) || (iova + size - 1) >> bits)
		return -ERANGE;

	old = phys_to_virt(ttbr0 & FREEZE_OA);
	top = old[FREEZE_ENTRY(iova, 1)];
	if ((top & 3) != 3)
		return -ENOENT;
	old = phys_to_virt(top & FREEZE_OA);
	mid = old[FREEZE_ENTRY(iova, 2)];
	leaf = mid;
	if ((mid & 3) == 3) {
		old = phys_to_virt(mid & FREEZE_OA);
		leaf = old[FREEZE_ENTRY(iova, 3)];
		if ((leaf & 3) != 3)
			return -ENOENT;
	} else if ((mid & 3) != 1) {
		return -ENOENT;
	}
	/* a page, not a block, and not one of a contiguous run */
	leaf = (leaf & ~(FREEZE_OA | BIT_ULL(52))) | 3;
	top = (top & ~FREEZE_OA) | 3;

	memset(out, 0, FREEZE_SIZE);
#define FREEZE_AT(entry)	((u64 *)(out + (((entry) & FREEZE_OA) - tables)))
	for (at = 0; at < size; at += SZ_4K) {
		u64 *e = &l1[FREEZE_ENTRY(iova + at, 1)];

		if (!*e) {
			if (next >= tables + FREEZE_SIZE)
				return -ENOSPC;
			*e = next | top;
			next += SZ_4K;
		}
		l2 = FREEZE_AT(*e);
		e = &l2[FREEZE_ENTRY(iova + at, 2)];
		if (!*e) {
			if (next >= tables + FREEZE_SIZE)
				return -ENOSPC;
			*e = next | top;
			next += SZ_4K;
		}
		l3 = FREEZE_AT(*e);
		l3[FREEZE_ENTRY(iova + at, 3)] = (to + at) | leaf;
	}
	return 0;
}

/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The last code of the old kernel. Copied to a page of its own, mapped where it physically is, entered with x0 = the
 * physical address of struct last (main.c), interrupts off, one processor. arm64_relocate_new_kernel is the kernel's own.
 */
#include <linux/linkage.h>
#include <asm/assembler.h>
#include <asm/sysreg.h>

	/* the cache may hold older data of these pages, and would write it over what is written without it. x0 to x1 */
	.macro	forget
	mov	x9, x0
9:	dc	ivac, x9
	add	x9, x9, x15
	cmp	x9, x1
	b.lo	9b
	dsb	sy
	.endm

	.text
	.align	3
ENTRY(hakios_last)
	mrs	x12, sctlr_el1
	ldr	x13, =SCTLR_ELx_FLAGS
	bic	x12, x12, x13
	pre_disable_mmu_workaround
	msr	sctlr_el1, x12
	isb
	mov	x19, x0
	raw_dcache_line_size x15, x9

	ldr	x2, [x19, #24]			/* tables, 0: no screen */
	cbz	x2, 5f
	ldp	x0, x1, [x19, #32]		/* their place */
	forget
1:	ldp	x9, x10, [x2], #16
	stp	x9, x10, [x0], #16
	cmp	x0, x1
	b.lo	1b
	dsb	sy

	ldp	x5, x6, [x19, #48]		/* the context bank, TTBR0: one write, no moment without a picture */
	str	x6, [x5, #0x20]
	dsb	sy
	str	wzr, [x5, #0x618]		/* TLBIALL */
	dsb	sy
	str	wzr, [x5, #0x7f0]		/* TLBSYNC, TLBSTATUS */
	mov	x9, #0x100000
2:	ldr	w10, [x5, #0x7f4]
	tbz	w10, #0, 3f
	subs	x9, x9, #1
	b.ne	2b
3:	ldp	x0, x1, [x19, #64]		/* the picture: black, and nothing of Android's */
	forget
4:	stp	xzr, xzr, [x0], #16
	cmp	x0, x1
	b.lo	4b
	dsb	sy

5:	ldp	x0, x1, [x19]
	ldr	x9, [x19, #16]
	ic	iallu
	dsb	sy
	isb
	br	x9
	.ltorg
ENDPROC(hakios_last)
	.globl	hakios_last_end
hakios_last_end:

#include "relocate_kernel.S"

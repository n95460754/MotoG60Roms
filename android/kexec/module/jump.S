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

	/* a line for the next Android's /sys/fs/pstore/console-ramoops-0. All registers but x15 to x30 may change */
	.macro	say, text
	adr	x0, 8f
	bl	put
	b	7f
8:	.asciz	"\text"
	.align	2
7:
	.endm

	/* a section of its own: relocate_kernel.S counts from the start of its. The vectors need the alignment */
	.section .text.hakios, "ax"
	.align	11
ENTRY(hakios_last)
	mrs	x12, sctlr_el1
	ldr	x13, =SCTLR_ELx_FLAGS
	bic	x12, x12, x13
	pre_disable_mmu_workaround
	msr	sctlr_el1, x12
	isb
	mov	x19, x0
	ldr	x0, [x19, #80]			/* the log, 0: none. Kept where relocate_kernel.S does not write */
	msr	tpidr_el1, x0
	adr	x0, vectors
	msr	vbar_el1, x0
	isb
	say	"hakios: over: MMU off\n"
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

	say	"hakios: over: the display's tables are there\n"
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
3:	say	"hakios: over: the display uses them\n"
	ldp	x0, x1, [x19, #64]		/* the picture: black, and nothing of Android's */
	forget
4:	stp	xzr, xzr, [x0], #16
	cmp	x0, x1
	b.lo	4b
	dsb	sy

5:	say	"hakios: over: U-Boot is copied to its place\n"
	ldp	x0, x1, [x19]
	ldr	x9, [x19, #16]
	ic	iallu
	dsb	sy
	isb
	br	x9

	/* x0: text. As persistent_ram_write() of fs/pstore/ram_core.c: signature, start, size, then a ring */
put:	mrs	x1, tpidr_el1
	cbz	x1, 2f
	ldp	w2, w3, [x1, #4]
	add	x4, x1, #12
	ldr	w5, =0x40000 - 12
1:	ldrb	w6, [x0], #1
	cbz	w6, 3f
	strb	w6, [x4, w2, uxtw]
	add	w2, w2, #1
	cmp	w2, w5
	csel	w2, wzr, w2, hs
	cmp	w3, w5
	cinc	w3, w3, lo
	b	1b
3:	stp	w2, w3, [x1, #4]
	dsb	sy
2:	ret

	/* x20: number, 16 digits. x21, x22 change: nothing goes on after this */
hex:	mov	x22, x30
	mov	x21, #60
1:	lsr	x7, x20, x21
	and	x7, x7, #15
	adr	x0, digits
	add	x0, x0, x7, lsl #1
	bl	put
	subs	x21, x21, #4
	b.pl	1b
	ret	x22
digits:	.irp	d, 0,1,2,3,4,5,6,7,8,9,a,b,c,d,e,f
	.asciz	"\d"
	.endr
	.align	2

	/* nothing is expected here: say what it was, and restart (PSCI SYSTEM_RESET) */
fault:	say	"\nhakios: over: FAULT esr "
	mrs	x20, esr_el1
	bl	hex
	say	" elr "
	mrs	x20, elr_el1
	bl	hex
	say	" far "
	mrs	x20, far_el1
	bl	hex
	say	"\n"
	msr	tpidr_el1, xzr			/* once */
	movz	w0, #0x8400, lsl #16
	movk	w0, #9
	smc	#0
1:	wfe
	b	1b
	.ltorg

	.align	11
vectors:
	.rept	16
	.align	7
	b	fault
	.endr
ENDPROC(hakios_last)
	.globl	hakios_last_end
hakios_last_end:

	.text
#include "relocate_kernel.S"

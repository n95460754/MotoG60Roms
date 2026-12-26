/* SPDX-License-Identifier: GPL-2.0 */
/* What hakios-start says to hakios_kexec.ko, over ioctls of /proc/hakios_kexec */
#ifndef HAKIOS_KEXEC_H
#define HAKIOS_KEXEC_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define HAKIOS_SEGMENTS	8

struct hakios_segment {
	__u64 buf, bufsz;	/* in the caller's memory; behind bufsz up to memsz: zeros */
	__u64 mem, memsz;	/* physical, whole pages */
};

struct hakios_load {
	__u64 start;		/* physical; entered at EL1 with the MMU off and x0..x3 = 0 */
	__u32 segments;
	__u32 flags;
	struct hakios_segment seg[HAKIOS_SEGMENTS];
};

#define HAKIOS_LOAD	_IOW('H', 1, struct hakios_load)
#define HAKIOS_UNLOAD	_IO('H', 2)
/* 1: keep the screen on for the next kernel, or do not jump; 0: no screen (QEMU). Comes back only with an error. */
#define HAKIOS_JUMP	_IO('H', 3)

#endif

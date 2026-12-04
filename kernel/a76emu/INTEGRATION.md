# Hooking a76emu into XNU

`a76emu.c` is plain C with no XNU dependency. It goes into the macOS-ForSheng kernel build the same way the
Pixel 8a port links its own objects (`LD_KERNEL_ARCHIVES` in `build-fullos.sh`), and is called from the
synchronous exception handler for **EC 0x00 (unknown reason = UNDEFINED instruction)**.

## Where

`osfmk/arm64/sleh.c`, `sleh_synchronous()`: the `ESR_EC_UNCATEGORIZED` case calls
`handle_uncategorized(state)`. Before XNU turns the exception into `EXC_BAD_INSTRUCTION` (user: SIGILL) or a
panic (kernel), try the emulator:

```c
/* hanoip: Cortex-A76/A55 have no PAC/JSCVT/FlagM/FRINTTS/LRCPC2: emulate them (kernel/a76emu). */
#include "a76emu.h"

static int
hanoip_a76emu_read(void *ctx, uint64_t addr, void *buf, unsigned size)
{
	return *(int *)ctx ? ml_nofault_copy((vm_offset_t)addr, (vm_offset_t)buf, size) != size
	                   : copyin((user_addr_t)addr, buf, size);
}

static int
hanoip_a76emu_write(void *ctx, uint64_t addr, const void *buf, unsigned size)
{
	return *(int *)ctx ? ml_nofault_copy((vm_offset_t)buf, (vm_offset_t)addr, size) != size
	                   : copyout(buf, (user_addr_t)addr, size);
}

static void
hanoip_a76emu_barrier(void *ctx)
{
	(void)ctx;
	__builtin_arm_dmb(DMB_ISH);
}

/* Returns true when the instruction was emulated and the thread can simply continue. */
static bool
hanoip_try_emulate(arm_saved_state_t *state, uint32_t insn, bool from_kernel)
{
	struct a76emu_state s;
	int kernel = from_kernel;
	struct a76emu_mem mem = { hanoip_a76emu_read, hanoip_a76emu_write, hanoip_a76emu_barrier, &kernel };

	for (int i = 0; i < 29; i++) s.x[i] = get_saved_state_reg(state, i);
	s.x[29] = get_saved_state_fp(state);
	s.x[30] = get_saved_state_lr(state);
	s.sp    = get_saved_state_sp(state);
	s.pc    = get_saved_state_pc(state);
	s.nzcv  = get_saved_state_cpsr(state) & 0xF0000000;
	/* FP/SIMD: copy the thread's NEON state (arm_neon_saved_state64_t) into s.v, s.fpsr, s.fpcr
	 * only for the FP instructions (FJCVTZS, FRINT*): check the opcode first to keep the hot
	 * PAC path cheap. */

	if (a76emu_step(&s, insn, &mem, kernel) != A76EMU_HANDLED)
		return false;   /* A76EMU_FAULT: let XNU deliver the data abort / SIGSEGV as usual */

	/* copy s back: x0..x30, sp, pc, cpsr NZCV (keep the other SPSR bits), NEON state if touched */
	...
	return true;
}
```

`handle_uncategorized()` reads the instruction at `pc` (already done there for the `brk`/`udf` checks); add,
before its "illegal instruction" path:

```c
	if (hanoip_try_emulate(state, instr, PSR64_IS_KERNEL(get_saved_state_cpsr(state))))
		return;
```

## Rules

* **Count the traps.** Keep a per-opcode counter (`sysctl kern.hanoip_a76emu`): every trap costs a few hundred
  nanoseconds, so a high count for one binary means `tools/pacfix` should rewrite it ahead of time.
* **Kernel code must not depend on traps for PAC.** The kernelcache is rewritten with
  `pacfix.py rewrite --kernel`; traps from EL1 are a safety net (and must never recurse: the emulator itself is
  compiled with `-mbranch-protection=none` and without `ptrauth` so it contains no PAC instructions).
* **Build the kernel without PAC.** XNU's own sources: configure the build without `HAS_APPLE_PAC` and
  with `-mbranch-protection=none`, and make `grade_binary()` accept `CPU_SUBTYPE_ARM64E` processes (their PAC
  instructions are rewritten or emulated; their signed-pointer data simply never gets signed).

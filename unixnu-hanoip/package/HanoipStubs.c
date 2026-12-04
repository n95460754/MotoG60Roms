/*
 * hanoip board symbols the macOS 27.3 profile's kernel patches expect from a board (sheng defines them in
 * its source-storage and boot-diagnostic code). Milestone 1 has neither, so they take their "off" values.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* macos-owner-root-authenticated-open.patch: no owner-verified root yet, so openat_dprotected_np returns
 * EAUTH (the patch's own answer when nothing was accepted). dev_t is a 32-bit int; NODEV is -1. */
volatile int native_owner_root_accepted = 0;
volatile int native_owner_root_mount_device = -1;

/* ArmCpu sets this to its PSCI suspend routine when sleep is enabled; XNU's sleep path calls it if non-NULL. */
void (*arm64_platform_sleep_hook)(int boot_cpu) = 0;

/* macos-droidvm-k27-parity.patch: exit() calls the board's exit trace (weak); nothing to trace here. */
void native_exit_trace(int pid, const char *name, int status);
void
native_exit_trace(int pid, const char *name, int status)
{
	(void)pid;
	(void)name;
	(void)status;
}

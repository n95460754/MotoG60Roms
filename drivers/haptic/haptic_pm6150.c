/*
 * The vibration motor of the Motorola Moto G60 on the PM6150's vibrator supply, for a board that lists "haptic-pm6150".
 * board/haptic.c hands over to this file, with the same boot-arg haptic=N. Where the supply is and its voltages are the
 * board's vibrator { }; what is written, and its limits, is pm6150_vibrator_core.h.
 *
 *   haptic=1   a look, reading only
 *   haptic=2   ... and one pulse (haptic_ms=N, default 50, 200 at most)
 *   haptic=3   (and above) the motor for Darwin until the run ends: what it plays on its "Actuator" device comes to
 *              /dev/hakios-haptic as samples of one channel; a waveform is a tap (haptic_tap_ms, default 50), one that
 *              goes on a vibration. The motor has one strength.
 *
 * NOT YET RUN ON A PHONE. Written against Motorola's kernel source and tested with a model of the supply.
 */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <miscfs/devfs/devfs.h>
#include <sys/conf.h>
#include <sys/board/input.h>        /* hakios_spmi_lock() */
#include <sys/systm.h>
#include <sys/uio.h>

#include "kernel.h"
#include "board.h"
#include "log.h"

extern void HakiosHapticsReady(void);             /* iokit/Kernel/BoardHaptics.cpp */
extern void HakiosHapticsGone(void);
void hakios_haptic_pm6150_init(uint32_t level_asked);
void hakios_haptic_pm6150_quiesce(void);

static bool leaving;

HAKIOS_DEFINE_SAY(!leaving && ml_get_interrupts_enabled())

#include "mmio.h"
#include "time.h"
#include "spmi.h"
#include "pm6150_vibrator_core.h"

static struct hakios_spmi arb;
static uint32_t level, channel;
static vm_offset_t write_channel;
static struct vib vib;
static struct vib_service service = { .tap_us = VIB_TAP_MS * 1000 };

/* ---- the bus: a transfer the arbiter drops now and then is asked for again, twice at most ---- */

static const char *
transfer(bool writes, uint8_t reg, uint8_t *value)
{
	const char *problem = NULL;

	for (int tries = 0; tries < 3; tries++) {
		if (!leaving) {
			hakios_spmi_lock();     /* (at the run's end the others are stopped, perhaps holding it) */
		}
		problem = writes ? hakios_spmi_write(write_channel, reg, *value) :
		    hakios_spmi_read(hakios_spmi_observer(&arb, channel), reg, value, 1);
		if (!leaving) {
			hakios_spmi_unlock();
		}
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	return problem;
}

static bool
reg_read(uint8_t reg, uint8_t *value)
{
	return transfer(false, reg, value) == NULL;
}

static bool
reg_write(uint8_t reg, uint8_t value)
{
	return write_channel != 0 && transfer(true, reg, &value) == NULL;
}

static const struct vib_bus bus = { .read = reg_read, .write = reg_write, .wait_us = spin_us };

/* The supply's channel, found and ours to write through. */
static bool
find(void)
{
	const uint32_t id = hakios_board()->vibrator.supply;

	if (!hakios_spmi_map(&arb)) {
		say("haptic: PMIC arbiter version %#x: not one this driver knows\n", arb.version);
		return false;
	}
	for (uint32_t n = 0; n < arb.channels; n++) {
		const uint32_t map = hakios_spmi_channel_map(&arb, n);

		if (map != 0 && SPMI_ID_OF(map) == id && hakios_spmi_channel_owner(&arb, n) == arb.system) {
			channel = n;
			say("haptic: channel %u is the vibrator's supply (%#x), and ours\n", n, id);
			return true;
		}
	}
	say("haptic: no channel of ours is the vibrator's supply (%#x)\n", id);
	return false;
}

static bool
look(void)
{
	static const uint8_t shown[] = { 0x04, 0x05, VIB_STATUS, VIB_VOLTAGE_LOW, VIB_VOLTAGE_HIGH, VIB_ENABLE };

	for (unsigned i = 0; i < sizeof(shown); i++) {
		uint8_t value = 0;

		if (!reg_read(shown[i], &value)) {
			say("haptic: 0x%02x NOT READ\n", shown[i]);
			return false;
		}
		say("haptic: 0x%02x reads 0x%02x\n", shown[i], value);
	}
	return true;
}

static void
pulse(uint32_t ms)
{
	bool ok;

	ms = ms < 10 ? 10 : ms > 200 ? 200 : ms;
	say("haptic: a pulse of %u ms: %u mV, then %u mV\n", ms, vib.overdrive_mv, vib.mv);
	ok = vib_start(&vib);
	if (ok) {
		sleep_ms(ms < VIB_OVERDRIVE_US / 1000 ? ms : VIB_OVERDRIVE_US / 1000);
		if (ms > VIB_OVERDRIVE_US / 1000 && (ok = vib_settle(&vib))) {
			sleep_ms(ms - VIB_OVERDRIVE_US / 1000);
		}
		ok = vib_stop(&vib) && ok;
	}
	say("haptic: the pulse: %s\n", ok ? "done, every write read back" : vib.why != NULL ? vib.why : "failed");
}

/* ---- the motor for Darwin ---- */

#define SILENT_BELOW            256             /* of 32768: samples no larger are silence */

static volatile struct vib_heard heard;
static int wake_channel;
static volatile bool asleep;

/* From the audio server's I/O thread: never waits. */
static int
haptic_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	int16_t samples[256];
	int error = 0;

	while (uio_resid(uio) >= 2) {
		user_ssize_t bytes = uio_resid(uio);
		bool loud = false;

		if (bytes > (user_ssize_t)sizeof(samples)) {
			bytes = sizeof(samples);
		}
		bytes &= ~(user_ssize_t)1;
		if ((error = uiomove((caddr_t)samples, (int)bytes, uio)) != 0) {
			break;
		}
		for (unsigned i = 0; i < bytes / 2; i++) {
			loud |= samples[i] > SILENT_BELOW || samples[i] < -SILENT_BELOW;
		}
		if (loud) {
			const uint64_t now = now_us();

			if (heard.loud_us == 0 || heard.quiet_us > heard.loud_us || now - heard.loud_us >= VIB_ACTIVE_US) {
				heard.onset_us = now;
			}
			heard.loud_us = now;
			__builtin_arm_dmb(11);  /* (seen before `asleep' is read: serve() looks again after setting it) */
			if (asleep) {
				thread_wakeup(&wake_channel);
			}
		} else {
			heard.quiet_us = now_us();
		}
	}
	return error;
}

static int
haptic_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	return 0;
}

static const struct cdevsw haptic_cdevsw = {
	.d_open = haptic_open, .d_close = haptic_open, .d_read = eno_rdwrt, .d_write = haptic_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static struct vib_heard
heard_now(void)
{
	return (struct vib_heard){ .loud_us = heard.loud_us, .quiet_us = heard.quiet_us, .onset_us = heard.onset_us };
}

static bool
something_new(void)
{
	const struct vib_heard h = heard_now();

	return vib_active(&h, now_us()) && h.onset_us != service.played_onset;
}

static void
serve(void)
{
	int major = cdevsw_add(-1, &haptic_cdevsw);

	if (major < 0 || devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-haptic") == NULL) {
		say("haptic: /dev/hakios-haptic cannot be made\n");
		return;
	}
	say("haptic: THE MOTOR PLAYS WHAT DARWIN PLAYS ON ITS ACTUATOR (/dev/hakios-haptic) from here on, until the run ends\n");
	HakiosHapticsReady();
	while (!vib.broken && !leaving) {
		const struct vib_heard h = heard_now();

		switch (vib_next(&service, &h, now_us())) {
		case VIB_START:
			(void)vib_start(&vib);
			break;
		case VIB_SETTLE:
			(void)vib_settle(&vib);
			break;
		case VIB_STOP:
			(void)vib_stop(&vib);
			break;
		case VIB_NOTHING:
			break;
		}
		if (service.state != VIB_IDLE || something_new()) {
			sleep_ms(4);
			continue;
		}
		assert_wait(&wake_channel, THREAD_UNINT);
		asleep = true;
		__builtin_arm_dmb(11);
		if (something_new()) {
			clear_wait(current_thread(), THREAD_AWAKENED);
		} else {
			thread_block(THREAD_CONTINUE_NULL);
		}
		asleep = false;
	}
	HakiosHapticsGone();
	say("haptic: the motor is given up on: %s (played %u times, %u cut at %u ms)\n", vib.why != NULL ? vib.why : "the run ends",
	    service.plays, service.capped, VIB_MAX_MS);
}

static void
haptic_thread(__unused void *parameter, __unused wait_result_t result)
{
	uint32_t ms = VIB_TAP_MS;

	say("haptic: the PM6150's vibrator supply, level %u: %s\n", level, level == 1 ? "a look, reading only" : level == 2 ?
	    "one pulse" : "the motor for Darwin");
	if (find() && look() && level >= 2) {
		write_channel = hakios_spmi_map_write(&arb, channel);
		if (!vib_init(&vib, &bus, hakios_board()->vibrator.millivolts, hakios_board()->vibrator.overdrive_millivolts)) {
			say("haptic: %s\n", vib.why);
		} else if (level == 2) {
			PE_parse_boot_argn("haptic_ms", &ms, sizeof(ms));
			pulse(ms);
		} else {
			serve();
		}
	}
	say("haptic: done\n");
	thread_terminate(current_thread());
}

void
hakios_haptic_pm6150_init(uint32_t level_asked)
{
	uint32_t tap_ms = VIB_TAP_MS;
	thread_t thread;

	level = level_asked > 3 ? 3 : level_asked;
	PE_parse_boot_argn("haptic_tap_ms", &tap_ms, sizeof(tap_ms));
	service.tap_us = (tap_ms < 10 ? 10 : tap_ms > 200 ? 200 : tap_ms) * 1000;
	if (kernel_thread_start(haptic_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

/* At the run's end and on a panic's way out: off, if it was ever on. */
void
hakios_haptic_pm6150_quiesce(void)
{
	leaving = true;
	if (write_channel != 0 && vib.on) {
		(void)vib_stop(&vib);
	}
}

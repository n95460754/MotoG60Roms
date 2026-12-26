/*
 * The backlight driver's way to a PM6150L's WLED (board: backlight { type = "wled" }): the bus, and what
 * board/backlight.c calls. What is written, in which order and within which limits is wled_core.h.
 *
 * NOT YET RUN ON A PHONE. Written against Motorola's kernel source and tested with a model of the block.
 */
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>        /* hakios_spmi_lock() */
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "log.h"

static bool leaving;

HAKIOS_DEFINE_SAY(!leaving && ml_get_interrupts_enabled())

#include "mmio.h"
#include "time.h"
#include "spmi.h"
#include "wled_core.h"

bool hakios_wled_start(uint32_t ctrl, uint32_t least, uint32_t most, bool use, uint32_t *shown);
bool hakios_wled_set(uint32_t raw);
void hakios_wled_restore(uint32_t raw);

static struct hakios_spmi arb;
static struct wled wled;
static uint32_t channels[2];
static vm_offset_t write_channels[2];

/* a transfer the arbiter drops now and then is asked for again, twice at most */
static bool
transfer(bool writes, enum wled_block block, uint8_t reg, uint8_t *value)
{
	const char *problem = NULL;

	for (int tries = 0; tries < 3; tries++) {
		if (!leaving) {
			hakios_spmi_lock();     /* (at the run's end the others are stopped, perhaps holding it) */
		}
		problem = writes ? hakios_spmi_write(write_channels[block], reg, *value) :
		    hakios_spmi_read(hakios_spmi_observer(&arb, channels[block]), reg, value, 1);
		if (!leaving) {
			hakios_spmi_unlock();
		}
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	return problem == NULL;
}

static bool
reg_read(enum wled_block block, uint8_t reg, uint8_t *value)
{
	return transfer(false, block, reg, value);
}

static bool
reg_write(enum wled_block block, uint8_t reg, uint8_t value)
{
	return write_channels[block] != 0 && transfer(true, block, reg, &value);
}

static const struct wled_bus bus = { .read = reg_read, .write = reg_write, .wait_us = spin_us };

static bool
find(enum wled_block block, uint32_t id)
{
	for (uint32_t n = 0; n < arb.channels; n++) {
		const uint32_t map = hakios_spmi_channel_map(&arb, n);

		if (map != 0 && SPMI_ID_OF(map) == id && hakios_spmi_channel_owner(&arb, n) == arb.system) {
			channels[block] = n;
			return true;
		}
	}
	say("backlight: wled: no channel of ours is %#x\n", id);
	return false;
}

/* Looks; with `use' also gets ready to write. `ctrl' is the control block's peripheral; the sinks' is the next one. */
bool
hakios_wled_start(uint32_t ctrl, uint32_t least, uint32_t most, bool use, uint32_t *shown)
{
	if (!hakios_spmi_map(&arb)) {
		say("backlight: wled: PMIC arbiter version %#x: not one this driver knows\n", arb.version);
		return false;
	}
	if (!find(WLED_CTRL, ctrl) || !find(WLED_SINK, ctrl + 1)) {
		return false;
	}
	if (!wled_look(&wled, &bus, least, most)) {
		say("backlight: wled: left alone: %s\n", wled.stopped);
		return false;
	}
	say("backlight: wled: strings %#x on modulator %c, at %u of %u\n", wled.strings, 'A' + wled.modulator, wled.now,
	    WLED_FULL);
	*shown = wled.now;
	if (use) {
		write_channels[WLED_CTRL] = hakios_spmi_map_write(&arb, channels[WLED_CTRL]);
		write_channels[WLED_SINK] = hakios_spmi_map_write(&arb, channels[WLED_SINK]);
		if (write_channels[WLED_CTRL] == 0 || write_channels[WLED_SINK] == 0) {
			say("backlight: wled: its channels cannot be mapped\n");
			return false;
		}
	}
	return true;
}

bool
hakios_wled_set(uint32_t raw)
{
	const bool was = wled.stopped != NULL;

	if (wled_set(&wled, raw)) {
		return true;
	}
	if (!was) {
		say("backlight: wled: nothing more is written: %s\n", wled.stopped);
	}
	return false;
}

/* The run's end, perhaps in a panic: lit for the loader, unless the block reported a fault. */
void
hakios_wled_restore(uint32_t raw)
{
	leaving = true;
	if (write_channels[WLED_SINK] != 0) {
		(void)wled_set(&wled, raw);
	}
}

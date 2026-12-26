/*
 * The panel light of a phone whose LEDs hang on a PM6150L's WLED ("WLED5"): what is written to it, in which order and
 * within which limits, apart from the kernel (board/backlight_wled.c has the bus; the host test has a model of the chip).
 *
 * Registers and order: Motorola's kernel for the phone (drivers/video/backlight/qcom-spmi-wled.c) and its device tree.
 *
 * The bootloader sets the block up: how many strings, their current, the boost's voltage and current limits. None of
 * that is written here: a block found unconfigured is left alone. Only the brightness and the block's own switch are.
 *
 * Going up is in steps. Motorola's kernel warns that a jump from the converter's low-light mode to its bright one draws
 * a boost current of up to 1.7 A, "a risk for hardware, even pmic damage", and waits at two levels on the way.
 */
#ifndef _HAKIOS_WLED_CORE_H
#define _HAKIOS_WLED_CORE_H

#include <stdbool.h>
#include <stdint.h>

enum wled_block { WLED_CTRL, WLED_SINK };

struct wled_bus {
	bool (*read)(enum wled_block block, uint8_t reg, uint8_t *value);
	bool (*write)(enum wled_block block, uint8_t reg, uint8_t value);
	void (*wait_us)(uint32_t us);
};

/* the control block */
#define WLED_FAULTS             0x08
#define  WLED_FAULT_OVP         0x02            /* the boost's voltage too high: a string is open */
#define  WLED_FAULT_SHORT       0x04
#define WLED_MODULE             0x46            /* [7] on */
#define WLED_PBUS_SYNC          0xef            /* 0 before the block is switched on, 3 before it is switched off */
/* the sink block */
#define WLED_STRINGS            0x46            /* [7:4] the strings in use */
#define WLED_MOD_ENABLE(m)      ((uint8_t)(0x50 + 0x10 * (m)))
#define WLED_MOD_WIDTH(m)       ((uint8_t)(0x52 + 0x10 * (m)))  /* 0: 12 bits */
#define WLED_MOD_LOW(m)         ((uint8_t)(0x53 + 0x10 * (m)))
#define WLED_MOD_HIGH(m)        ((uint8_t)(0x54 + 0x10 * (m)))
#define WLED_SYNC               0x65            /* a modulator's bit set, then cleared: it takes its new brightness */
#define WLED_STRING_SOURCE(n)   ((uint8_t)(0x73 + 0x10 * (n)))  /* [1:0] the modulator of string n */
#define WLED_FLASH_CLEAR        0xb6

#define WLED_FULL               0xfffu
#define WLED_LEAST              (WLED_FULL / 1000)      /* the block's own lower limit, 0.1 % */
#define WLED_SOFT_START_US      10000

/* the levels waited at on the way up (qcom,wled-bl-step-sequence of the phone) */
static const struct { uint16_t level, wait_ms; } wled_steps[] = { { 0xff, 5 }, { 0x800, 6 } };
#define WLED_STEPS              (sizeof(wled_steps) / sizeof(wled_steps[0]))

struct wled {
	const struct wled_bus *bus;
	uint16_t least, most;                   /* the panel's */
	uint16_t now;                           /* what the block shows; 0: off */
	uint8_t strings, modulator;
	bool ready;                             /* wled_look() found it as the bootloader leaves it */
	const char *stopped;                    /* why nothing more is written; NULL: all is well */
};

static inline bool
wled_may_write(enum wled_block block, uint8_t reg)
{
	if (block == WLED_CTRL) {
		return reg == WLED_MODULE || reg == WLED_PBUS_SYNC;
	}
	return reg == WLED_MOD_LOW(0) || reg == WLED_MOD_HIGH(0) || reg == WLED_MOD_LOW(1) || reg == WLED_MOD_HIGH(1) ||
	    reg == WLED_SYNC || reg == WLED_FLASH_CLEAR;
}

static inline bool
wled_stop(struct wled *w, const char *why)
{
	if (w->stopped == 0) {
		w->stopped = why;
	}
	return false;
}

static inline bool
wled_write(struct wled *w, enum wled_block block, uint8_t reg, uint8_t value)
{
	if (!wled_may_write(block, reg)) {
		return wled_stop(w, "a register that is not ours to write");
	}
	return w->bus->write(block, reg, value) || wled_stop(w, "a write failed");
}

/* Reads only. False: not a block this driver takes over, and `stopped' says why. */
static inline bool
wled_look(struct wled *w, const struct wled_bus *bus, uint32_t least, uint32_t most)
{
	uint8_t module, strings, faults, value, low, high;
	bool first = true;

	*w = (struct wled){ .bus = bus };
	if (least < WLED_LEAST || most > WLED_FULL || least >= most) {
		return wled_stop(w, "the board's limits are no 12 bit brightness");
	}
	w->least = (uint16_t)least;
	w->most = (uint16_t)most;
	if (!bus->read(WLED_CTRL, WLED_MODULE, &module) || !bus->read(WLED_CTRL, WLED_FAULTS, &faults) ||
	    !bus->read(WLED_SINK, WLED_STRINGS, &strings)) {
		return wled_stop(w, "it does not answer");
	}
	w->strings = strings >> 4;
	if (!(module & 0x80) || w->strings == 0) {
		return wled_stop(w, "the bootloader has not lit it");
	}
	if (faults & (WLED_FAULT_OVP | WLED_FAULT_SHORT)) {
		return wled_stop(w, "it reports a fault");
	}
	for (unsigned n = 0; n < 4; n++) {
		if (!(w->strings & (1u << n))) {
			continue;
		}
		if (!bus->read(WLED_SINK, WLED_STRING_SOURCE(n), &value)) {
			return wled_stop(w, "it does not answer");
		}
		value &= 3;
		if (value > 1 || (!first && value != w->modulator)) {
			return wled_stop(w, "its strings are not on one modulator");
		}
		w->modulator = value;
		first = false;
	}
	if (!bus->read(WLED_SINK, WLED_MOD_ENABLE(w->modulator), &value) || !(value & 0x80)) {
		return wled_stop(w, "its modulator is off");
	}
	if (!bus->read(WLED_SINK, WLED_MOD_WIDTH(w->modulator), &value) || value != 0) {
		return wled_stop(w, "its brightness is not 12 bits wide");
	}
	if (!bus->read(WLED_SINK, WLED_MOD_LOW(w->modulator), &low) || !bus->read(WLED_SINK, WLED_MOD_HIGH(w->modulator), &high)) {
		return wled_stop(w, "it does not answer");
	}
	w->now = (uint16_t)(((high & 0x0f) << 8) | low);
	w->ready = true;
	return true;
}

static inline bool
wled_put(struct wled *w, uint16_t raw)
{
	const uint8_t low = (uint8_t)raw, high = (uint8_t)(raw >> 8), bit = (uint8_t)(1u << w->modulator);
	uint8_t a = 0, b = 0;

	if (!wled_write(w, WLED_SINK, WLED_MOD_LOW(w->modulator), low) ||
	    !wled_write(w, WLED_SINK, WLED_MOD_HIGH(w->modulator), high) ||
	    !wled_write(w, WLED_SINK, WLED_SYNC, bit) || !wled_write(w, WLED_SINK, WLED_SYNC, 0)) {
		return false;
	}
	if (!w->bus->read(WLED_SINK, WLED_MOD_LOW(w->modulator), &a) ||
	    !w->bus->read(WLED_SINK, WLED_MOD_HIGH(w->modulator), &b) || a != low || (b & 0x0f) != high) {
		return wled_stop(w, "the brightness does not read back");
	}
	return true;
}

static inline bool
wled_switch(struct wled *w, bool on)
{
	uint8_t module;

	if (!w->bus->read(WLED_CTRL, WLED_MODULE, &module)) {
		return wled_stop(w, "it does not answer");
	}
	module = on ? (uint8_t)(module | 0x80) : (uint8_t)(module & 0x7f);
	if (!wled_write(w, WLED_CTRL, WLED_PBUS_SYNC, on ? 0 : 3) || !wled_write(w, WLED_CTRL, WLED_MODULE, module)) {
		return false;
	}
	if (on) {
		if (!wled_write(w, WLED_SINK, WLED_FLASH_CLEAR, 0)) {
			return false;
		}
		w->bus->wait_us(WLED_SOFT_START_US);
	}
	return true;
}

/*
 * The brightness: 0 is off, anything else is held between the panel's limits. False: not done, and nothing more will be
 * (`stopped'). After a fault the block is switched off once, and stays so: an open or shorted string is not driven on.
 */
static inline bool
wled_set(struct wled *w, uint32_t raw)
{
	uint16_t target;
	uint8_t faults;

	if (!w->ready || w->stopped != 0) {
		return false;
	}
	if (raw == 0) {
		if (w->now != 0 && !wled_switch(w, false)) {
			return false;
		}
		w->now = 0;
		return true;
	}
	if (!w->bus->read(WLED_CTRL, WLED_FAULTS, &faults)) {
		return wled_stop(w, "it does not answer");
	}
	if (faults & (WLED_FAULT_OVP | WLED_FAULT_SHORT)) {
		(void)wled_switch(w, false);
		w->now = 0;
		return wled_stop(w, "it reports a fault: switched off");
	}
	target = raw < w->least ? w->least : raw > w->most ? w->most : (uint16_t)raw;
	for (unsigned i = 0; i < WLED_STEPS && w->now < target; i++) {
		if (w->now >= wled_steps[i].level || target <= wled_steps[i].level) {
			continue;
		}
		if (!wled_put(w, wled_steps[i].level)) {
			return false;
		}
		w->bus->wait_us(wled_steps[i].wait_ms * 1000u);
		if (w->now == 0 && !wled_switch(w, true)) {
			return false;
		}
		w->now = wled_steps[i].level;
	}
	if (target != w->now) {
		if (!wled_put(w, target) || (w->now == 0 && !wled_switch(w, true))) {
			return false;
		}
		w->now = target;
	}
	return true;
}

#endif /* _HAKIOS_WLED_CORE_H */

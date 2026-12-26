/*
 * The vibration motor of the Motorola Moto G60 (hanoip): an ordinary motor on a supply of the PM6150 made for it. What
 * is written to that supply, in what order and for how long; nothing here knows of a kernel, so tests/ runs it with a model.
 *
 * Facts from Motorola's leds-qpnp-vibrator-ldo.c (names and numbers, no code) and the phone's device tree:
 *   0x08 [7]    the supply is up. Asked every 100 us, 1 ms at most; not up by then: switched off again
 *   0x40, 0x41  the voltage in millivolts, low byte first, in steps of 8, 1504 to 3544
 *   0x46 [7]    on
 *   A start is at the overdrive voltage; 30 ms later it goes down to the running voltage.
 *
 * Limits here: only those three registers are written, each read back; never above the board's voltages; no run longer than
 * VIB_MAX_MS, then as long a rest; one failure, and nothing but "off" is written for the rest of the run.
 */
#ifndef PM6150_VIBRATOR_CORE_H
#define PM6150_VIBRATOR_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIB_STATUS              0x08
#define  VIB_READY              0x80
#define VIB_VOLTAGE_LOW         0x40
#define VIB_VOLTAGE_HIGH        0x41
#define VIB_ENABLE              0x46
#define  VIB_ON                 0x80

#define VIB_MV_LEAST            1504
#define VIB_MV_MOST             3544
#define VIB_MV_STEP             8
#define VIB_OVERDRIVE_US        30000
#define VIB_MAX_MS              1000            /* (Android's driver: 15000) */
#define VIB_TAP_MS              50              /* Android's shortest: the motor has to get going */
#define VIB_OFF_TRIES           5

struct vib_bus {
	bool (*read)(uint8_t reg, uint8_t *value);
	bool (*write)(uint8_t reg, uint8_t value);
	void (*wait_us)(uint32_t us);
};

struct vib {
	const struct vib_bus *bus;
	uint16_t mv, overdrive_mv;
	bool on, broken;
	const char *why;                        /* what broke it */
};

static inline bool
vib_fail(struct vib *v, const char *why)
{
	if (!v->broken) {
		v->broken = true;
		v->why = why;
	}
	return false;
}

/* The voltage as it is written: up to the next step. 0: not one this supply is for. */
static inline uint16_t
vib_step_mv(uint32_t mv)
{
	mv = (mv + VIB_MV_STEP - 1) / VIB_MV_STEP * VIB_MV_STEP;
	return mv < VIB_MV_LEAST || mv > VIB_MV_MOST ? 0 : (uint16_t)mv;
}

static inline bool
vib_init(struct vib *v, const struct vib_bus *bus, uint32_t mv, uint32_t overdrive_mv)
{
	v->bus = bus;
	v->mv = vib_step_mv(mv);
	v->overdrive_mv = vib_step_mv(overdrive_mv);
	v->on = v->broken = false;
	v->why = NULL;
	if (v->mv == 0 || v->overdrive_mv < v->mv) {
		return vib_fail(v, "the board's voltages are not ones for this supply");
	}
	return true;
}

static inline bool
vib_put(struct vib *v, uint8_t reg, uint8_t value)
{
	uint8_t back = 0;

	if (v->broken) {
		return false;
	}
	if (reg != VIB_VOLTAGE_LOW && reg != VIB_VOLTAGE_HIGH && reg != VIB_ENABLE) {
		return vib_fail(v, "a register that is not to be written");
	}
	if (!v->bus->write(reg, value) || !v->bus->read(reg, &back)) {
		return vib_fail(v, "the power chip does not answer");
	}
	return back == value ? true : vib_fail(v, "a write that does not read back");
}

/*
 * High byte, low byte, high byte: whether the chip takes each byte at once or both with the high one, it ends up at `mv',
 * and on the way down it is never above where it was. (Upwards only while the supply is off.)
 */
static inline bool
vib_voltage(struct vib *v, uint16_t mv)
{
	return vib_put(v, VIB_VOLTAGE_HIGH, (uint8_t)(mv >> 8)) && vib_put(v, VIB_VOLTAGE_LOW, (uint8_t)mv) &&
	       vib_put(v, VIB_VOLTAGE_HIGH, (uint8_t)(mv >> 8));
}

/* Off, whatever went wrong before: a motor left on would run until the battery is empty. */
static inline bool
vib_stop(struct vib *v)
{
	for (int tries = 0; tries < VIB_OFF_TRIES; tries++) {
		uint8_t now = 0xff;

		if (tries != 0) {
			v->bus->wait_us(1000);
		}
		if (v->bus->read(VIB_ENABLE, &now) && v->bus->write(VIB_ENABLE, (uint8_t)(now & ~VIB_ON)) &&
		    v->bus->read(VIB_ENABLE, &now) && !(now & VIB_ON)) {
			v->on = false;
			return true;
		}
	}
	return vib_fail(v, "IT DOES NOT SWITCH OFF");
}

static inline bool
vib_start(struct vib *v)
{
	uint8_t now = 0;

	if (v->broken || v->on) {
		return false;
	}
	if (!v->bus->read(VIB_ENABLE, &now)) {
		return vib_fail(v, "the power chip does not answer");
	}
	if (now & VIB_ON) {
		return vib_fail(v, "it is on, and not by us");
	}
	if (!vib_voltage(v, v->overdrive_mv)) {
		return false;
	}
	v->on = true;                           /* (from before the write: one that lands and does not read back is on too) */
	if (vib_put(v, VIB_ENABLE, now | VIB_ON)) {
		for (int asked = 0; asked < 10; asked++) {
			uint8_t status = 0;

			v->bus->wait_us(100);
			if (v->bus->read(VIB_STATUS, &status) && (status & VIB_READY)) {
				return true;
			}
		}
		(void)vib_fail(v, "the supply did not come up in 1 ms");
	}
	(void)vib_stop(v);
	return false;
}

/* From the start's voltage to the running one. */
static inline bool
vib_settle(struct vib *v)
{
	if (v->on && vib_voltage(v, v->mv)) {
		return true;
	}
	(void)vib_stop(v);
	return false;
}

/* ---- when: what Darwin plays on its actuator, as taps and vibrations -------------------------------------- */

#define VIB_ACTIVE_US           30000           /* a write that was not silence counts for this long */

struct vib_heard {
	uint64_t loud_us, quiet_us;             /* the last write that was not silence, and that was; 0: none yet */
	uint64_t onset_us;                      /* when Darwin's last waveform began */
};

enum vib_do { VIB_NOTHING, VIB_START, VIB_SETTLE, VIB_STOP };

struct vib_service {
	enum { VIB_IDLE, VIB_FAST, VIB_RUNNING, VIB_REST } state;
	uint64_t since, rest_until, played_onset;
	uint32_t tap_us;
	unsigned plays, capped;
};

static inline bool
vib_active(const struct vib_heard *h, uint64_t now)
{
	return h->loud_us != 0 && now - h->loud_us < VIB_ACTIVE_US;
}

/* What is to be done now. The state is as if it was: on a failure the caller stops the service. */
static inline enum vib_do
vib_next(struct vib_service *s, const struct vib_heard *h, uint64_t now)
{
	const bool active = vib_active(h, now);

	switch (s->state) {
	case VIB_REST:
		if (now < s->rest_until) {
			return VIB_NOTHING;
		}
		s->state = VIB_IDLE;
		/* fall through */
	case VIB_IDLE:
		if (!active || h->onset_us == s->played_onset) {
			return VIB_NOTHING;
		}
		s->state = VIB_FAST;
		s->since = now;
		s->played_onset = h->onset_us;
		s->plays++;
		return VIB_START;
	case VIB_FAST:
	case VIB_RUNNING:
		if (now - s->since >= VIB_MAX_MS * 1000ull) {
			s->state = VIB_REST;
			s->rest_until = now + VIB_MAX_MS * 1000ull;
			s->capped++;
			return VIB_STOP;
		}
		/* a tap has its length; what Darwin goes on playing (nothing silent since it began) goes on */
		if (now - s->since >= s->tap_us && !(active && h->quiet_us < h->onset_us)) {
			s->state = VIB_IDLE;
			return VIB_STOP;
		}
		if (s->state == VIB_FAST && now - s->since >= VIB_OVERDRIVE_US) {
			s->state = VIB_RUNNING;
			return VIB_SETTLE;
		}
		return VIB_NOTHING;
	}
	return VIB_NOTHING;
}

#endif

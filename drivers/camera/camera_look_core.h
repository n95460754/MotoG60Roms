/*
 * A first look at a phone's cameras: each sensor powered up alone, asked over I2C who it is, and powered down again.
 * The order, the bus and what may be sent are here, apart from the kernel (board/camera_look.c); the host test has a
 * model of the pins with chips on them.
 *
 * What is sent is an address, or an address and a register's number to read from. A register's number is only sent to
 * the addresses image sensors use: an EEPROM with short register numbers would take the second byte of a long one for
 * data and keep it, and the EEPROMs hold the factory's calibration.
 */
#ifndef _HAKIOS_CAMERA_LOOK_CORE_H
#define _HAKIOS_CAMERA_LOOK_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define LOOK_NO_PIN             0xff

struct look_sensor {
	const char *name;
	uint8_t sda, scl;
	uint8_t clock, clock_pin;               /* MCLKn, and the pin it comes out of */
	uint8_t reset;                          /* low: held in reset */
	const char *rail;                       /* an LDO by its command database name; NULL: none */
	uint16_t rail_mv;
	uint8_t supplies[3];                    /* pins that switch the other supplies on, in this order */
};

struct look_bus {
	void (*line)(uint8_t pin, bool release);        /* low, or let go (the pull-up holds it high) */
	bool (*sense)(uint8_t pin);
	void (*drive)(uint8_t pin, bool high);
	bool (*rail)(const char *name, uint16_t mv);    /* 0 mV: off */
	bool (*clock)(uint8_t n, uint8_t pin, bool on);
	void (*wait_us)(uint32_t us);
};

struct look_found {
	uint8_t address;
	bool wide_ok, narrow_ok;
	uint8_t samsung[2];                     /* registers 0x0000, 0x0001 */
	uint8_t omnivision[3];                  /* 0x300a to 0x300c */
	uint8_t narrow[2];                      /* 0x02, 0x03 of a sensor with short register numbers */
};
#define LOOK_FOUND_MOST         8

/* the addresses (7 bits) image sensors answer at */
static inline bool
look_is_sensor(uint8_t address)
{
	return address == 0x10 || address == 0x1a || address == 0x20 || address == 0x21 || address == 0x2d ||
	    address == 0x36 || address == 0x3c || address == 0x3d;
}

static inline void
look_start(const struct look_bus *b, const struct look_sensor *s)
{
	b->line(s->sda, true);
	b->line(s->scl, true);
	b->line(s->sda, false);
	b->line(s->scl, false);
}

static inline void
look_stop(const struct look_bus *b, const struct look_sensor *s)
{
	b->line(s->sda, false);
	b->line(s->scl, true);
	b->line(s->sda, true);
}

static inline bool
look_send(const struct look_bus *b, const struct look_sensor *s, uint8_t value)
{
	bool taken;

	for (int i = 7; i >= 0; i--) {
		b->line(s->sda, (value >> i) & 1);
		b->line(s->scl, true);
		b->line(s->scl, false);
	}
	b->line(s->sda, true);
	b->line(s->scl, true);
	taken = !b->sense(s->sda);
	b->line(s->scl, false);
	return taken;
}

static inline uint8_t
look_take(const struct look_bus *b, const struct look_sensor *s, bool more)
{
	uint8_t value = 0;

	b->line(s->sda, true);
	for (int i = 0; i < 8; i++) {
		b->line(s->scl, true);
		value = (uint8_t)(value << 1 | (b->sense(s->sda) ? 1 : 0));
		b->line(s->scl, false);
	}
	b->line(s->sda, !more);
	b->line(s->scl, true);
	b->line(s->scl, false);
	b->line(s->sda, true);
	return value;
}

static inline bool
look_there(const struct look_bus *b, const struct look_sensor *s, uint8_t address)
{
	bool taken;

	look_start(b, s);
	taken = look_send(b, s, (uint8_t)(address << 1));
	look_stop(b, s);
	return taken;
}

/* `number' registers from `reg' on, its number sent as `width' bytes; refused for an address that is no sensor's */
static inline bool
look_read(const struct look_bus *b, const struct look_sensor *s, uint8_t address, uint16_t reg, unsigned width,
    uint8_t *out, unsigned number)
{
	bool ok;

	if (!look_is_sensor(address)) {
		return false;
	}
	look_start(b, s);
	ok = look_send(b, s, (uint8_t)(address << 1)) && (width == 1 || look_send(b, s, (uint8_t)(reg >> 8))) &&
	    look_send(b, s, (uint8_t)reg);
	if (ok) {
		look_start(b, s);
		ok = look_send(b, s, (uint8_t)(address << 1 | 1));
	}
	for (unsigned i = 0; ok && i < number; i++) {
		out[i] = look_take(b, s, i + 1 < number);
	}
	look_stop(b, s);
	return ok;
}

/* Everything of this sensor's off again, the last on first; safe at any point of the way up, and twice. */
static inline void
look_down(const struct look_bus *b, const struct look_sensor *s)
{
	b->drive(s->reset, false);
	(void)b->clock(s->clock, s->clock_pin, false);
	b->wait_us(1000);
	for (int i = 2; i >= 0; i--) {
		if (s->supplies[i] != LOOK_NO_PIN) {
			b->drive(s->supplies[i], false);
		}
	}
	if (s->rail != 0) {
		(void)b->rail(s->rail, 0);
	}
	/* (the bus let go: a line held high would feed a chip that has no power) */
	b->line(s->sda, true);
	b->line(s->scl, true);
	b->wait_us(20000);
}

/*
 * One sensor: how many chips answered (-1: it could not be powered up, or its bus is held low), the first of them in
 * `found'. It is off again when this returns.
 */
static inline int
look_at(const struct look_bus *b, const struct look_sensor *s, struct look_found found[LOOK_FOUND_MOST])
{
	int n = 0;

	b->drive(s->reset, false);
	if (s->rail != 0 && !b->rail(s->rail, s->rail_mv)) {
		look_down(b, s);
		return -1;
	}
	for (unsigned i = 0; i < 3; i++) {
		if (s->supplies[i] != LOOK_NO_PIN) {
			b->drive(s->supplies[i], true);
			b->wait_us(1000);
		}
	}
	if (!b->clock(s->clock, s->clock_pin, true)) {
		look_down(b, s);
		return -1;
	}
	b->wait_us(5000);
	b->drive(s->reset, true);
	b->wait_us(20000);
	b->line(s->sda, true);
	b->line(s->scl, true);
	b->wait_us(100);
	if (!b->sense(s->sda) || !b->sense(s->scl)) {
		look_down(b, s);
		return -1;
	}
	for (uint8_t address = 0x08; address < 0x78; address++) {
		struct look_found *f = &found[n];

		if (!look_there(b, s, address)) {
			continue;
		}
		if (n < LOOK_FOUND_MOST) {
			*f = (struct look_found){ .address = address };
			f->narrow_ok = look_read(b, s, address, 0x02, 1, f->narrow, 2);
			f->wide_ok = look_read(b, s, address, 0x0000, 2, f->samsung, 2) &&
			    look_read(b, s, address, 0x300a, 2, f->omnivision, 3);
			n++;
		}
	}
	look_down(b, s);
	return n;
}

#endif /* _HAKIOS_CAMERA_LOOK_CORE_H */

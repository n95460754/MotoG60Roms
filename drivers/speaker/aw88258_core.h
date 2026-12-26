/*
 * The Awinic amplifier (AW88258 family, "awinic,aw882xx_smartpa") at the Moto G60's one loudspeaker: what is written to
 * it and in what order. Nothing here knows of a kernel or a bus: tests/ runs it with a model of the chip.
 *
 * Facts from Motorola's aw882xx.c, aw882xx.h and aw882xx_reg.h (names and numbers, no code): registers of 16 bits, high
 * byte first on the bus; chip ID 0x1852; the tuning file is pairs of 16 bit little-endian words, register and value.
 *
 * What is done differently from Motorola's driver, on purpose:
 *   - the tuning file itself powers the chip up and unmutes it half way through. Here it stays powered down and muted,
 *     at the lowest volume, until aw_start()
 *   - the file may only write the registers of AW_WRITABLE. 0x72 to 0x77 burn the chip's one-time memory: never
 *   - Android protects the loudspeaker with an algorithm in the audio DSP that is not there under HakiOS. So the volume
 *     has a ceiling, AW_CEILING_DB, and the booster's current is held at the lowest limit Android itself uses
 */
#ifndef AW88258_CORE_H
#define AW88258_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AW_CHIP_ID              0x1852

#define AW_ID                   0x00
#define AW_SYSST                0x01
#define  AW_ST_UNDER_VOLTAGE    (1u << 14)
#define  AW_ST_BOOST_CURRENT    (1u << 11)
#define  AW_ST_OVER_VOLTAGE     (1u << 10)
#define  AW_ST_NO_CLOCK         (1u << 5)
#define  AW_ST_CLOCK            (1u << 4)
#define  AW_ST_OVER_CURRENT     (1u << 3)
#define  AW_ST_HOT              (1u << 1)
#define  AW_ST_PLL              (1u << 0)
#define  AW_ST_RUNS             (AW_ST_CLOCK | AW_ST_PLL)
#define  AW_ST_FAULTS           (AW_ST_UNDER_VOLTAGE | AW_ST_BOOST_CURRENT | AW_ST_OVER_VOLTAGE | AW_ST_OVER_CURRENT | AW_ST_HOT)
#define AW_SYSCTRL              0x04
#define  AW_POWER_DOWN          (1u << 0)
#define AW_SYSCTRL2             0x05
#define  AW_MUTE                (1u << 4)
#define  AW_BOOST_MASK          0x000fu         /* the booster's peak current: 1.5 A + 0.25 A x n */
#define  AW_BOOST_MOST          4u              /* 2.5 A: the least in the device tree's low-battery and cold tables */
#define AW_I2SCTRL              0x06
#define  AW_I2S_MODE            0x0300u         /* 0: standard I2S */
#define  AW_I2S_WIDTH           0x00c0u         /* 0: 16 bits */
#define  AW_I2S_CLOCKS          0x0030u         /* 0: 32 bit clocks a frame */
#define  AW_I2S_RATE            0x000fu         /* 8: 48 kHz */
#define AW_VOLUME               0x0c            /* [15:8] down by 6 dB x [7:4] + 0.5 dB x [3:0] */
#define AW_SPEECH_CAL           0x56            /* VTMCTRL3: from the chip's own calibration, not from the file */
#define AW_PLLCTRL1             0x66
#define  AW_PLL_NOT_8_16_32     (1u << 14)      /* set for 44.1, 48 kHz and above */
#define AW_FUSE_VOLTAGE         0x78            /* EFRH [9:0], signed */
#define AW_FUSE_CURRENT         0x7a            /* EFRM1 [9:0], signed */

#define AW_CEILING_DB           (-20)
#define AW_FLOOR_DB             (-90)
#define AW_FADE_DB              6
#define AW_FILE_MOST            512             /* bytes (Motorola's: 144) */

struct aw_bus {
	bool (*read)(uint8_t reg, uint16_t *value);
	bool (*write)(uint8_t reg, uint16_t value);
	void (*wait_ms)(uint32_t ms);
};

struct aw_amp {
	const struct aw_bus *bus;
	bool ready, playing;
	int db;                                 /* the volume while it plays */
	uint16_t status;                        /* SYSST as last read */
	unsigned written, differ;               /* registers of the file; those that read back otherwise */
	const char *why;
};

static inline bool
aw_writable(uint32_t reg)
{
	return (reg >= 0x03 && reg <= 0x0f) || reg == 0x20 || reg == 0x38 || (reg >= 0x50 && reg <= 0x56) || reg == 0x59 ||
	       reg == 0x5a || (reg >= 0x60 && reg <= 0x6b) || reg == 0x70 || reg == 0x71;
}

static inline bool
aw_fail(struct aw_amp *a, const char *why)
{
	a->why = why;
	return false;
}

/* The volume field for so many decibels (0 or below), kept between the floor and the ceiling. */
static inline uint8_t
aw_volume_code(int db)
{
	unsigned down;

	db = db > AW_CEILING_DB ? AW_CEILING_DB : db < AW_FLOOR_DB ? AW_FLOOR_DB : db;
	down = (unsigned)-db;
	return (uint8_t)(down / 6 << 4 | down % 6 * 2);
}

/* The tuning file whole and of a kind this port runs with: checked before anything of it is sent. NULL, or what is wrong. */
static inline const char *
aw_file_problem(const uint8_t *file, size_t size)
{
	bool power = false, mute = false, format = false, volume = false;

	if (file == NULL || size == 0 || size > AW_FILE_MOST || size % 4 != 0) {
		return "it is not a list of registers";
	}
	for (size_t i = 0; i < size; i += 4) {
		const uint32_t reg = file[i] | (uint32_t)file[i + 1] << 8, value = file[i + 2] | (uint32_t)file[i + 3] << 8;

		if (!aw_writable(reg)) {
			return "it writes a register that is not to be written";
		}
		power |= reg == AW_SYSCTRL;
		mute |= reg == AW_SYSCTRL2;
		volume |= reg == AW_VOLUME;
		if (reg == AW_I2SCTRL) {
			format = true;
			if (value & (AW_I2S_MODE | AW_I2S_CLOCKS)) {
				return "it is for another sound format than the port's";
			}
		}
	}
	return power && mute && format && volume ? NULL : "a register every tuning file has is missing";
}

/* A value of the file as it is sent: powered down, muted, at the lowest volume, 16 bits at 48 kHz, the booster held. */
static inline uint16_t
aw_file_value(uint8_t reg, uint16_t value)
{
	switch (reg) {
	case AW_SYSCTRL:
		return value | AW_POWER_DOWN;
	case AW_SYSCTRL2:
		if ((value & AW_BOOST_MASK) > AW_BOOST_MOST) {
			value = (uint16_t)((value & ~AW_BOOST_MASK) | AW_BOOST_MOST);
		}
		return value | AW_MUTE;
	case AW_I2SCTRL:
		return (uint16_t)((value & ~(AW_I2S_WIDTH | AW_I2S_RATE)) | 8);
	case AW_VOLUME:
		return (uint16_t)((value & 0xff) | aw_volume_code(AW_FLOOR_DB) << 8);
	case AW_PLLCTRL1:
		return value | AW_PLL_NOT_8_16_32;
	}
	return value;
}

static inline int
aw_signed10(uint16_t value)
{
	return (value & 0x200) ? (int)(value & 0x3ff) - 0x400 : (int)(value & 0x3ff);
}

/* 8192 x (1000 + current) / (1000 + voltage), both from the chip's one-time memory (only read) */
static inline uint16_t
aw_speech_cal(uint16_t fuse_current, uint16_t fuse_voltage)
{
	return (uint16_t)(8192 * (1000 + aw_signed10(fuse_current)) / (1000 + aw_signed10(fuse_voltage)));
}

static inline bool
aw_put(struct aw_amp *a, uint8_t reg, uint16_t value)
{
	uint16_t back = 0;

	if (!aw_writable(reg)) {
		return aw_fail(a, "a register that is not to be written");
	}
	if (!a->bus->write(reg, value) || !a->bus->read(reg, &back)) {
		return aw_fail(a, "the amplifier does not answer");
	}
	return back == value ? true : aw_fail(a, "a write that does not read back");
}

static inline bool
aw_put_bits(struct aw_amp *a, uint8_t reg, uint16_t mask, uint16_t value)
{
	uint16_t now = 0;

	if (!a->bus->read(reg, &now)) {
		return aw_fail(a, "the amplifier does not answer");
	}
	return aw_put(a, reg, (uint16_t)((now & ~mask) | (value & mask)));
}

/* Muted and powered down, each tried whatever the other did. */
static inline bool
aw_off(struct aw_amp *a)
{
	const bool muted = aw_put_bits(a, AW_SYSCTRL2, AW_MUTE, AW_MUTE);
	const bool down = aw_put_bits(a, AW_SYSCTRL, AW_POWER_DOWN, AW_POWER_DOWN);

	a->playing = false;
	return muted && down;
}

static inline bool
aw_identify(struct aw_amp *a, uint16_t *id)
{
	*id = 0;
	for (int tries = 0; tries < 5; tries++) {
		if (a->bus->read(AW_ID, id) && *id == AW_CHIP_ID) {
			return true;
		}
		a->bus->wait_ms(5);
	}
	return aw_fail(a, *id == 0 ? "nobody answers" : "it is not the chip expected");
}

/* Identified and configured; silent and powered down after it. The port's bit clock runs already. */
static inline bool
aw_prepare(struct aw_amp *a, const struct aw_bus *bus, const uint8_t *file, size_t size, int db)
{
	uint16_t id, current = 0, voltage = 0;
	const char *problem = aw_file_problem(file, size);

	*a = (struct aw_amp){ .bus = bus, .db = db };
	if (problem != NULL) {
		return aw_fail(a, problem);
	}
	if (!aw_identify(a, &id) || !aw_off(a)) {
		return false;
	}
	for (size_t i = 0; i < size; i += 4) {
		const uint8_t reg = file[i];
		const uint16_t value = aw_file_value(reg, (uint16_t)(file[i + 2] | file[i + 3] << 8));
		uint16_t back = 0;

		if (reg == AW_SPEECH_CAL) {
			continue;
		}
		if (!bus->write(reg, value) || !bus->read(reg, &back)) {
			return aw_fail(a, "the amplifier does not answer");
		}
		a->written++;
		if (back == value) {
			continue;
		}
		if (reg == AW_SYSCTRL || reg == AW_SYSCTRL2 || reg == AW_I2SCTRL || reg == AW_VOLUME || reg == AW_PLLCTRL1) {
			return aw_fail(a, "a write that does not read back");
		}
		a->differ++;                    /* (a register may have bits of the chip's own: counted, and said) */
	}
	if (!bus->read(AW_FUSE_CURRENT, &current) || !bus->read(AW_FUSE_VOLTAGE, &voltage)) {
		return aw_fail(a, "the amplifier does not answer");
	}
	if (!aw_put(a, AW_SPEECH_CAL, aw_speech_cal(current, voltage))) {
		return false;
	}
	a->ready = true;
	return true;
}

static inline bool
aw_set_volume(struct aw_amp *a, int db)
{
	return aw_put_bits(a, AW_VOLUME, 0xff00, (uint16_t)(aw_volume_code(db) << 8));
}

/* The volume while it plays, or for the next start. */
static inline bool
aw_volume(struct aw_amp *a, int db, int *before)
{
	if (!a->ready || (a->playing && !aw_set_volume(a, db))) {
		return false;
	}
	if (before != NULL) {
		*before = a->db;
	}
	a->db = db;
	return true;
}

static inline bool
aw_runs(uint16_t status)
{
	return (status & AW_ST_RUNS) == AW_ST_RUNS && (status & AW_ST_FAULTS) == 0;
}

/* Powered up; the sound let through, from the lowest volume up, only when the chip has the clock and no complaint. */
static inline bool
aw_start(struct aw_amp *a)
{
	bool runs = false;
	const int target = a->db > AW_CEILING_DB ? AW_CEILING_DB : a->db < AW_FLOOR_DB ? AW_FLOOR_DB : a->db;

	if (!a->ready) {
		return aw_fail(a, "it is not prepared");
	}
	if (a->playing) {
		return true;
	}
	if (aw_put_bits(a, AW_SYSCTRL2, AW_MUTE, AW_MUTE) && aw_set_volume(a, AW_FLOOR_DB) &&
	    aw_put_bits(a, AW_SYSCTRL, AW_POWER_DOWN, 0)) {
		for (int tries = 0; tries < 10 && !runs; tries++) {
			a->bus->wait_ms(2);
			runs = a->bus->read(AW_SYSST, &a->status) && aw_runs(a->status);
		}
		if (!runs) {
			(void)aw_fail(a, "no clock, or a fault, 20 ms after the power-up");
		} else if (aw_put_bits(a, AW_SYSCTRL2, AW_MUTE, 0)) {
			bool ok = true;

			a->playing = true;
			for (int db = AW_FLOOR_DB; ok && db < target; db += AW_FADE_DB) {
				ok = aw_set_volume(a, db);
				a->bus->wait_ms(1);
			}
			if (ok && aw_set_volume(a, target)) {
				return true;
			}
		}
	}
	{
		const char *why = a->why;

		(void)aw_off(a);
		a->why = why;
	}
	return false;
}

/* While it plays. A read that goes unanswered is asked again: three times. */
static inline bool
aw_healthy(struct aw_amp *a)
{
	for (int tries = 0; tries < 3; tries++) {
		if (a->bus->read(AW_SYSST, &a->status)) {
			return aw_runs(a->status) ? true : aw_fail(a, "a fault, or the clock is gone");
		}
		a->bus->wait_ms(2);
	}
	return aw_fail(a, "the amplifier does not answer");
}

/* Between sounds: down to the lowest volume, muted, powered down; the configuration is kept.
 * With a fault or no clock there is no fading: muted at once. */
static inline bool
aw_pause(struct aw_amp *a)
{
	if (!a->ready) {
		return false;
	}
	if (a->playing && aw_healthy(a)) {
		for (int db = a->db > AW_CEILING_DB ? AW_CEILING_DB : a->db; db > AW_FLOOR_DB; db -= AW_FADE_DB) {
			if (!aw_set_volume(a, db)) {
				break;
			}
			a->bus->wait_ms(1);
		}
	}
	return aw_off(a);
}

#endif

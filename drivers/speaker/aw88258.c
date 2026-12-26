/*
 * The loudspeaker's amplifier of the Motorola Moto G60, an Awinic of the AW88258 family, for a board that lists
 * "speaker-aw88258". The sound itself comes from the audio DSP (board/sm7150_adsp.c) over the same port as on the Pixel 4a;
 * this file takes the place of the Pixel's amplifiers behind the hakios_amp_*() calls (board/cs35l41.c hands over).
 *
 * Which pins, which half of the pin controller and which address is the board's amplifier { }. What is written to the chip,
 * and the limits, is aw88258_core.h. The tuning is the phone's own file: fw/aw882xx_spk_reg.bin of the RAM disk.
 *
 *   amp=1      a look at the pins, reading only. Nothing of the DSP is needed
 *   amp=2      ... the reset released, the chip's identity read, the reset back. Nothing is written to the chip
 *   adsp=7     (sm7150_adsp.c) configured and powered up with the port's clock, no samples: silent
 *   adsp=8     a tone at -20 dBFS; adsp_below=N decibels down, 20 at least
 *   adsp=9     Darwin's sound. AW_CEILING_DB holds here too
 *
 * NOT YET RUN ON A PHONE. Written against Motorola's kernel source and tested with a model of the chip.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "log.h"
#include "mmio.h"
#include "time.h"

/* the two halves of the pin controller the parts are in: the bus's, which tlmm.h and i2c_gpio.h use, and the reset's */
static vm_offset_t bus_pins, reset_pins;
#define HAKIOS_TLMM             bus_pins
#include "tlmm.h"
#include "i2c_gpio.h"
#include "aw88258_core.h"

#define say                     hakios_say
#define WIRED                   (&hakios_board()->amplifier)
#define RESET_CFG               (reset_pins + 0x1000UL * WIRED->reset)
#define RESET_IO                (RESET_CFG + 4)
#define TUNING_NAME             "aw882xx_spk_reg.bin"

extern const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);

void hakios_aw88258_look(uint32_t level);
bool hakios_aw88258_prepare(int vol_db);
bool hakios_aw88258_start(void);
bool hakios_aw88258_pause(void);
bool hakios_aw88258_healthy(void);
void hakios_aw88258_stop(void);
bool hakios_aw88258_volume(int vol_db, int *before);
unsigned hakios_aw88258_count(void);
void hakios_aw88258_quiesce(void);

static LCK_GRP_DECLARE(bus_lock_group, "hakios-aw88258-i2c");
static LCK_MTX_DECLARE(bus_lock, &bus_lock_group);
static struct i2c_gpio i2c_bus;
static struct aw_amp amp;
static bool released;

static bool
map(void)
{
	if (bus_pins == 0) {
		bus_pins = ml_io_map(WIRED->bus_pins, TLMM_SIZE);
	}
	if (reset_pins == 0) {
		reset_pins = ml_io_map(WIRED->reset_pins, TLMM_SIZE);
	}
	i2c_bus.sda = WIRED->sda;
	i2c_bus.scl = WIRED->scl;
	return bus_pins != 0 && reset_pins != 0;
}

static void
reset_line(bool high)
{
	wr(RESET_IO, high ? 2 : 0);             /* the level first, so that the pin never drives the wrong one */
	wr(RESET_CFG, CFG_OUTPUT);
	released = high;
}

/* Low 1 ms, high, ready 2 ms later (Motorola's driver); twice that here. */
static void
release(void)
{
	reset_line(false);
	sleep_ms(2);
	reset_line(true);
	sleep_ms(5);
}

/* One register: its number, then two bytes, the high one first; for a read, after a repeated start. */
static bool
transfer(uint8_t reg, uint16_t *value, bool writes)
{
	const uint8_t address = (uint8_t)(WIRED->address << 1);
	bool answered;

	lck_mtx_lock(&bus_lock);
	if (!i2c_gpio_take(&i2c_bus)) {
		lck_mtx_unlock(&bus_lock);
		return false;
	}
	i2c_gpio_start(&i2c_bus);
	answered = i2c_gpio_write(&i2c_bus, address) && i2c_gpio_write(&i2c_bus, reg);
	if (answered && writes) {
		answered = i2c_gpio_write(&i2c_bus, (uint8_t)(*value >> 8)) && i2c_gpio_write(&i2c_bus, (uint8_t)*value);
	} else if (answered) {
		i2c_gpio_start(&i2c_bus);
		answered = i2c_gpio_write(&i2c_bus, address | 1);
		if (answered) {
			const uint8_t high = i2c_gpio_read(&i2c_bus, true);

			*value = (uint16_t)(high << 8 | i2c_gpio_read(&i2c_bus, false));
		}
	}
	i2c_gpio_stop(&i2c_bus);
	i2c_gpio_give_back(&i2c_bus);
	lck_mtx_unlock(&bus_lock);
	return answered;
}

static bool
reg_read(uint8_t reg, uint16_t *value)
{
	return transfer(reg, value, false);
}

static bool
reg_write(uint8_t reg, uint16_t value)
{
	return transfer(reg, &value, true);
}

static const struct aw_bus bus = { .read = reg_read, .write = reg_write, .wait_ms = sleep_ms };

/* boot-arg amp=N, from cs35l41.c's start */
void
hakios_aw88258_look(uint32_t level)
{
	uint32_t found_cfg, found_io;
	uint16_t id = 0;

	if (!map()) {
		say("amp: the pins cannot be mapped\n");
		return;
	}
	found_cfg = rd(RESET_CFG);
	found_io = rd(RESET_IO);
	say("amp: gpio%u (reset) %#x %#x, gpio%u (data) %#x %#x, gpio%u (clock) %#x %#x\n", WIRED->reset, found_cfg, found_io,
	    WIRED->sda, rd(GPIO_CFG(WIRED->sda)), rd(GPIO_IO(WIRED->sda)), WIRED->scl, rd(GPIO_CFG(WIRED->scl)), rd(GPIO_IO(WIRED->scl)));
	if (level < 2) {
		return;
	}
	amp = (struct aw_amp){ .bus = &bus };
	release();
	say("amp: at 0x%02x: %s, ID 0x%04x\n", WIRED->address, aw_identify(&amp, &id) ? "THE AMPLIFIER ANSWERS" : amp.why, id);
	wr(RESET_IO, found_io & 2);
	wr(RESET_CFG, found_cfg);
	released = false;
}

bool
hakios_aw88258_prepare(int vol_db)
{
	uint64_t size = 0;
	const uint8_t *file = hakios_image_file("fw", TUNING_NAME, &size, NULL);

	if (amp.ready) {
		return true;
	}
	if (file == NULL) {
		say("amp: no fw/%s in the RAM disk: take it from the phone's own /vendor/firmware\n", TUNING_NAME);
		return false;
	}
	if (!map()) {
		return false;
	}
	release();
	if (!aw_prepare(&amp, &bus, file, (size_t)size, vol_db)) {
		say("amp: not used: %s. Back into reset\n", amp.why);
		reset_line(false);
		return false;
	}
	say("amp: configured, silent: %u registers written, %u read back otherwise; %d dB asked for, %d at the loudest\n", amp.written,
	    amp.differ, vol_db, AW_CEILING_DB);
	return true;
}

void
hakios_aw88258_stop(void)
{
	if (released) {
		if (amp.ready) {
			(void)aw_pause(&amp);
		}
		reset_line(false);
		say("amp: in reset\n");
	}
	amp.ready = amp.playing = false;
}

static bool
or_stop(bool ok)
{
	if (!ok && amp.ready) {
		say("amp: %s (status 0x%04x): off for good\n", amp.why != NULL ? amp.why : "failed", amp.status);
		hakios_aw88258_stop();
	}
	return ok;
}

bool
hakios_aw88258_start(void)
{
	return or_stop(aw_start(&amp));
}

bool
hakios_aw88258_pause(void)
{
	return or_stop(aw_pause(&amp));
}

bool
hakios_aw88258_healthy(void)
{
	return amp.ready && or_stop(aw_healthy(&amp));
}

bool
hakios_aw88258_volume(int vol_db, int *before)
{
	return aw_volume(&amp, vol_db, before);
}

unsigned
hakios_aw88258_count(void)
{
	return amp.ready ? 1 : 0;
}

/* On the way back to the loader: the reset line only. No I2C: a stopped processor may be holding the bus's lock. */
void
hakios_aw88258_quiesce(void)
{
	if (released) {
		reset_line(false);
	}
}

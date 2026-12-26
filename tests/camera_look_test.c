/* Host test of drivers/camera/camera_look_core.h: pins, supplies and I2C chips in a model, no phone, no kernel. */
#include <stdio.h>
#include <string.h>
#include "../drivers/camera/camera_look_core.h"

static const struct look_sensor cam = { "test", 17, 18, 0, 13, 23, "ldoa6", 1056, { 72, 46, LOOK_NO_PIN } };
static bool out[256], low[256], rail_on, clock_on, fail_rail, fail_clock, stuck;
static int order_bad, powered_wrong, eeprom_data;
/* two chips on the bus: a sensor at 0x10 with long register numbers, an EEPROM at 0x51 */
static struct { int bit, byte; uint8_t shift, address, bytes[8]; bool active, reading, drive_low; uint16_t pointer; } i2c;
static uint8_t chip_reg(uint16_t r) { return r == 0 ? 0x1a : r == 1 ? 0xd2 : r == 0x300a ? 0x56 : r == 0x300b ? 0x64 : r == 0x300c ? 0x42 : (uint8_t)(r ^ 0x5a); }
static bool alive(void) { return rail_on && out[72] && out[46] && clock_on && out[23]; }
static bool level(uint8_t pin) { if (stuck && pin == 17) { return false; } return !low[pin] && !(pin == 17 && i2c.drive_low); }

static void line(uint8_t pin, bool release)
{
	bool sda_was = level(17), scl_was = level(18);
	low[pin] = !release;
	if (pin == 17 && scl_was && level(18)) {                /* start or stop */
		if (sda_was && !level(17)) { i2c.active = true; i2c.bit = i2c.byte = 0; i2c.reading = false; i2c.drive_low = false; }
		else if (!sda_was && level(17)) { i2c.active = false; i2c.drive_low = false; }
		return;
	}
	if (pin != 18 || !i2c.active) { return; }
	if (!scl_was && level(18)) {                            /* rising: a bit is taken */
		if (i2c.bit < 8 && !i2c.reading) { i2c.shift = (uint8_t)(i2c.shift << 1 | level(17)); }
		if (i2c.bit == 8 && i2c.reading && i2c.byte > 0 && level(17)) { i2c.active = false; }       /* the last byte */
		i2c.bit++;
	} else if (scl_was && !level(18)) {                     /* falling: what comes next */
		i2c.drive_low = false;
		if (i2c.bit == 8 && !i2c.reading) {
			bool mine;
			if (i2c.byte == 0) { i2c.address = i2c.shift; }
			mine = alive() && (i2c.address >> 1 == 0x10 || i2c.address >> 1 == 0x51);
			if (!mine) { i2c.active = false; return; }
			if (i2c.byte > 0 && i2c.address >> 1 == 0x51) { eeprom_data++; }
			if (i2c.byte == 1) { i2c.pointer = i2c.shift; }
			if (i2c.byte == 2) { i2c.pointer = (uint16_t)(i2c.pointer << 8 | i2c.shift); }
			i2c.drive_low = true;
		} else if (i2c.bit == 9) {
			if (i2c.byte == 0 && (i2c.address & 1)) { i2c.reading = true; }
			i2c.byte++; i2c.bit = 0;
			if (i2c.reading) { i2c.shift = chip_reg(i2c.pointer++); i2c.drive_low = !(i2c.shift & 0x80); }
		} else if (i2c.reading && i2c.bit < 8) { i2c.drive_low = !((i2c.shift << i2c.bit) & 0x80); }
	}
}
static bool sense(uint8_t pin) { return level(pin); }
static void drive(uint8_t pin, bool high)
{
	if (pin == 23 && high && !(rail_on && out[72] && out[46] && clock_on)) { order_bad++; }
	if ((pin == 72 || pin == 46) && !high && out[pin] && (out[23] || clock_on)) { order_bad++; }
	if (pin != 23 && pin != 72 && pin != 46) { powered_wrong++; }
	out[pin] = high;
}
static bool rail(const char *n, uint16_t mv) { if (strcmp(n, "ldoa6") || (mv && mv != 1056)) { powered_wrong++; } if (mv && fail_rail) { return false; } rail_on = mv != 0; return true; }
static bool clock_(uint8_t n, uint8_t pin, bool on) { if (n != 0 || pin != 13) { powered_wrong++; } if (on && fail_clock) { return false; } clock_on = on; return true; }
static void wait_us(uint32_t us) { (void)us; }
static const struct look_bus bus = { line, sense, drive, rail, clock_, wait_us };
static bool all_off(void) { return !rail_on && !clock_on && !out[23] && !out[72] && !out[46] && !low[17] && !low[18]; }
static int tests, failed;
#define OK(c, what) do { tests++; if (!(c)) { failed++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while (0)

int main(void)
{
	struct look_found f[LOOK_FOUND_MOST];
	uint8_t v[2];
	int n = look_at(&bus, &cam, f);

	OK(n == 2 && f[0].address == 0x10 && f[1].address == 0x51, "both chips found");
	OK(f[0].wide_ok && f[0].samsung[0] == 0x1a && f[0].samsung[1] == 0xd2, "0x0000 read");
	OK(f[0].omnivision[0] == 0x56 && f[0].omnivision[1] == 0x64 && f[0].omnivision[2] == 0x42, "0x300a to 0x300c read");
	OK(eeprom_data == 0 && !f[1].wide_ok && !f[1].narrow_ok, "nothing but its address is ever sent to the EEPROM");
	OK(all_off() && order_bad == 0 && powered_wrong == 0, "off again, in order");
	OK(!look_read(&bus, &cam, 0x50, 0, 2, v, 2) && !look_read(&bus, &cam, 0x0c, 0, 1, v, 2), "a read elsewhere refused");
	fail_rail = true;  OK(look_at(&bus, &cam, f) == -1 && all_off(), "the LDO refused: all off"); fail_rail = false;
	fail_clock = true; OK(look_at(&bus, &cam, f) == -1 && all_off(), "no clock: all off"); fail_clock = false;
	stuck = true;      OK(look_at(&bus, &cam, f) == -1 && all_off(), "a bus held low: all off"); stuck = false;
	OK(look_at(&bus, &cam, f) == 2 && all_off(), "a second look the same");
	look_down(&bus, &cam); OK(all_off() && order_bad == 0, "down twice does no harm");
	printf("camera look: %d of %d ok\n", tests - failed, tests);
	return failed != 0;
}

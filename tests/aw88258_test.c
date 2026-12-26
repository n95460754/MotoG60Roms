/*
 * drivers/speaker/aw88258_core.h against a model of the amplifier. The model is made from Motorola's driver, not from a
 * chip: what both have wrong is not found here.
 *
 *   aw88258_test [aw882xx_spk_reg.bin]         with a phone's own tuning file, that one is used too
 */
#include <stdio.h>
#include <string.h>
#include "../drivers/speaker/aw88258_core.h"

static int failed;
#define CHECK(what, ok) do { bool ok_ = (ok); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); failed += !ok_; } while (0)

static uint16_t reg[128], faults, identity;
static bool clock_runs, deaf;
static int stuck_reg, reads_fail;
static unsigned forbidden, loudest, loud_unmuted, unmuted_without_clock, heard_in_setup, first_heard;
static bool setting_up;

static bool powered(void) { return !(reg[AW_SYSCTRL] & AW_POWER_DOWN); }
static bool heard(void) { return powered() && !(reg[AW_SYSCTRL2] & AW_MUTE); }
static unsigned half_db(void) { return (reg[AW_VOLUME] >> 12) * 12 + (reg[AW_VOLUME] >> 8 & 15); }

static bool
rd(uint8_t r, uint16_t *v)
{
	if (deaf || (reads_fail && reads_fail--)) return false;
	reg[AW_ID] = identity;
	reg[AW_SYSST] = (uint16_t)((powered() && clock_runs ? AW_ST_RUNS | 1u << 9 | 1u << 8 : 0) | (clock_runs ? 0 : AW_ST_NO_CLOCK) | faults);
	*v = reg[r];
	return true;
}
static bool
wr(uint8_t r, uint16_t v)
{
	bool before = heard();

	if (deaf) return false;
	if (!aw_writable(r)) forbidden++;
	if (r != stuck_reg) reg[r] = v;
	if (heard()) {
		if (setting_up) heard_in_setup++;
		if (!before) first_heard = half_db();
		if (!clock_runs) unmuted_without_clock++;
		if (!loud_unmuted || half_db() < loudest) loudest = half_db();
		loud_unmuted = 1;
	}
	return true;
}
static void wait(uint32_t ms) { (void)ms; }
static const struct aw_bus bus = { rd, wr, wait };
static struct aw_amp a;

/* registers as every tuning file has them; values made up here, with the power-up and unmute bits as the real one has them */
static const uint8_t made_up[] = {
	0x04, 0, 0x40, 0x44, 0x05, 0, 0x28, 0x00, 0x06, 0, 0x08, 0x14, 0x0c, 0, 0x64, 0x00, 0x56, 0, 0x34, 0x12, 0x60, 0, 0x01, 0x02,
	0x66, 0, 0x7f, 0x07,
};

static bool
fresh(const uint8_t *file, size_t size, int db)
{
	bool ok;

	memset(reg, 0, sizeof(reg));
	reg[AW_SYSCTRL] = 0x4003; reg[AW_SYSCTRL2] = 0x0038; reg[AW_I2SCTRL] = 0x14e8;
	reg[AW_FUSE_CURRENT] = 0x3f6; reg[AW_FUSE_VOLTAGE] = 20;          /* -10, 20 */
	identity = AW_CHIP_ID; clock_runs = true; deaf = false; stuck_reg = -1; reads_fail = 0; faults = 0; loud_unmuted = loudest = 0;
	setting_up = true;
	ok = aw_prepare(&a, &bus, file, size, db);
	setting_up = false;
	return ok;
}
#define FRESH(db) fresh(made_up, sizeof(made_up), db)

static bool
plays_well(void)
{
	return aw_start(&a) && heard() && half_db() == 40 && first_heard == 180 && aw_healthy(&a) && aw_pause(&a) && !heard() &&
	       !powered() && aw_start(&a) && heard() && aw_pause(&a) && !powered();
}

int
main(int argc, char **argv)
{
	CHECK("volume: 20, 21, 48 and 90 dB down", aw_volume_code(-20) == 0x34 && aw_volume_code(-21) == 0x36 && aw_volume_code(-48) == 0x80 &&
	    aw_volume_code(-102) == 0xf0);
	CHECK("never louder than the ceiling", aw_volume_code(0) == aw_volume_code(AW_CEILING_DB) && aw_volume_code(6) == 0x34);
	CHECK("the calibration, as Motorola's formula has it", aw_speech_cal(0x3f6, 20) == 8192 * 990 / 1020);

	CHECK("prepared: silent, powered down", FRESH(0) && !heard() && !powered() && a.differ == 0 && heard_in_setup == 0);
	CHECK("48 kHz, 16 bits, 32 clocks a frame", (reg[AW_I2SCTRL] & 0x3ff) == 8 && (reg[AW_PLLCTRL1] & AW_PLL_NOT_8_16_32));
	CHECK("the booster at 2.5 A", (reg[AW_SYSCTRL2] & 15) == 4);
	CHECK("calibration from the chip, not from the file", reg[AW_SPEECH_CAL] == aw_speech_cal(0x3f6, 20));
	CHECK("plays from the lowest volume up to 20 dB down, pauses, plays again", plays_well());
	CHECK("0 dB asked for: still 20 dB down at the loudest", loudest == 40);

	FRESH(-40);
	CHECK("a lower volume is kept", aw_start(&a) && half_db() == 80);
	int before = 0;
	CHECK("changed while it plays", aw_volume(&a, -30, &before) && before == -40 && half_db() == 60);

	FRESH(-20); clock_runs = false;
	CHECK("without a clock it never sounds", !aw_start(&a) && !heard() && !powered() && !a.playing);
	FRESH(-20); faults = AW_ST_HOT;
	CHECK("too hot at the start: off", !aw_start(&a) && !powered());
	FRESH(-20); aw_start(&a); faults = AW_ST_OVER_CURRENT;
	CHECK("over-current while it plays is seen", !aw_healthy(&a) && aw_pause(&a) && !powered());
	FRESH(-20); aw_start(&a); clock_runs = false;
	CHECK("a clock that goes away is seen", !aw_healthy(&a) && aw_pause(&a) && !heard());
	FRESH(-20); aw_start(&a); reads_fail = 2;
	CHECK("two lost reads are not a fault", aw_healthy(&a));
	FRESH(-20); aw_start(&a); deaf = true;
	CHECK("an amplifier that is gone is", !aw_healthy(&a));

	memset(reg, 0, sizeof(reg)); identity = 0x2113; deaf = false; stuck_reg = -1;
	unsigned volume = reg[AW_VOLUME];
	CHECK("another chip is not written to", !aw_prepare(&a, &bus, made_up, sizeof(made_up), -20) && reg[AW_VOLUME] == volume &&
	    reg[AW_SYSCTRL] == 0 && !aw_start(&a));
	identity = AW_CHIP_ID; stuck_reg = AW_SYSCTRL2;
	CHECK("a mute that does not stick: not used", !aw_prepare(&a, &bus, made_up, sizeof(made_up), -20) && !a.ready);

	uint8_t bad[sizeof(made_up)];
	memcpy(bad, made_up, sizeof(bad)); bad[20] = 0x74;
	CHECK("a file that would burn the one-time memory is refused", aw_file_problem(bad, sizeof(bad)) != NULL && !fresh(bad, sizeof(bad), -20));
	bad[20] = 0x60; bad[21] = 1;
	CHECK("a register above 0xff too", aw_file_problem(bad, sizeof(bad)) != NULL);
	CHECK("half a file, an empty one, none", aw_file_problem(made_up, 27) && aw_file_problem(made_up, 8) && aw_file_problem(made_up, 0) &&
	    aw_file_problem(NULL, 28));

	if (argc > 1) {
		static uint8_t file[AW_FILE_MOST + 1];
		FILE *f = fopen(argv[1], "rb");
		size_t size = f ? fread(file, 1, sizeof(file), f) : 0;

		if (f) fclose(f);
		CHECK("the phone's file: every register allowed", size && aw_file_problem(file, size) == NULL);
		CHECK("the phone's file: prepared in silence", fresh(file, size, -20) && !powered() && heard_in_setup == 0);
		printf("     %zu bytes, %u registers written\n", size, a.written);
		CHECK("the phone's file: plays", plays_well());
	}
	CHECK("nothing heard without a clock, no forbidden write, in any of it", unmuted_without_clock == 0 && forbidden == 0);
	printf("%s\n", failed ? "FAILED" : "all ok");
	return failed != 0;
}

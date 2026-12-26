/*
 * drivers/audio/wcd937x_mic_core.h against a model of the codec, the TX macro's decimator and the SoundWire bus. The model
 * is made from Motorola's driver, not from a chip: what both have wrong is not found here.
 */
#include <stdio.h>
#include <string.h>
#include "../drivers/audio/wcd937x_mic_core.h"

static int failed;
#define CHECK(what, ok) do { bool ok_ = (ok); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); failed += !ok_; } while (0)

static uint8_t codec[0x10000], slave[0x400];
static uint32_t macro[0x200], master[0x2000 / 4];
static bool deaf, bank_stuck;
static uint16_t stuck_reg;              /* a codec register that keeps its value */
static int fail_at, writes;             /* the n-th write to codec or macro is refused; 0: none */
static uint32_t now_us;
static unsigned bad_codec, bad_macro, bad_port;
static int loud_too_soon;               /* unmuted while the converter or its supply was off */

/* a sound comes through: every link of the chain is right, in the bank that is in use */
static bool
chain(void)
{
	const unsigned bank = master[MICS_STATUS / 4] & 1;
	const uint32_t port = master[(MICS_MASTER_PORT + 0x1124 + 0x40 * bank) / 4];

	return (codec[MICC_MICB3] & 0xc0) == 0x40 && (codec[MICC_CH2_SEL] & 0x80) && (codec[MICC_TX_CH2] & 0xe0) == 0x80 &&
	       (codec[MICC_TX_CH2] & 0x1f) == 12 && (codec[MICC_ANA_CLK] & 0x18) == 0x18 && (codec[MICC_DIG_CLK] & 0xf0) == 0xf0 &&
	       (codec[MICC_REQ] & 3) == 2 &&
	       slave[0x220 + 0x10 * bank] == 1 && slave[0x222 + 0x10 * bank] == 3 && slave[0x224 + 0x10 * bank] == 2 &&
	       slave[0x225 + 0x10 * bank] == 0 && port == 0x01000203u && (master[(MICS_FRAME + 0x40 * bank) / 4] & 0xff) == 0x0f &&
	       (macro[MICM_CTL / 4] & 0x3f) == 0x24 && (macro[MICM_MUX0_CFG0 / 4] & 0xf) == 3 && (macro[MICM_MUX0_CFG1 / 4] & 3) == 1 &&
	       !(macro[MICM_CFG0 / 4] & 0x80);
}

static bool refused(void) { return ++writes == fail_at || deaf; }

static bool
codec_change(uint16_t reg, uint8_t mask, uint8_t value)
{
	static const uint16_t may[] = { 0x300e, 0x300f, 0x3010, 0x3011, 0x3025, 0x306c, 0x306f, 0x3072, 0x3127, 0x3408, 0x3409, 0x3457 };
	bool known = false;

	for (unsigned i = 0; i < sizeof(may) / sizeof(may[0]); i++) known |= may[i] == reg;
	if (!known || (value & ~mask)) bad_codec++;
	if (reg == 0x3408 && (mask & 0x03)) bad_codec++;        /* the headphones' clocks */
	if (reg == 0x3409 && (mask & 0x0f)) bad_codec++;
	if (refused()) return false;
	if (reg != stuck_reg) codec[reg] = (uint8_t)((codec[reg] & ~mask) | value);
	return true;
}
static bool codec_read(uint16_t reg, uint8_t *value) { *value = codec[reg]; return !deaf; }

static bool
macro_change(uint32_t offset, uint32_t mask, uint32_t value)
{
	if (offset < 0x100 || offset > MICM_SEC7 || (offset & 3) || (value & ~mask)) { bad_macro++; return false; }
	if (refused()) return false;
	macro[offset / 4] = (macro[offset / 4] & ~mask) | value;
	if (offset == MICM_CTL && (macro[offset / 4] & 0x30) == 0x20 && mask == 0x10 && !chain()) loud_too_soon++;
	return true;
}
static uint32_t macro_read(uint32_t offset) { return macro[offset / 4]; }

static void
port(uint16_t reg, uint8_t value)
{
	if (reg < 0x220 || reg > 0x238) { bad_port++; return; }
	slave[reg] = value;
}
static void every(uint16_t reg, uint8_t value) { if (reg != 0xe0 && reg != 0xf0) bad_port++; else slave[reg] = value; }

static void
change_bank(uint16_t reg, uint8_t value)
{
	const unsigned bank = reg == 0x70;

	if ((reg != 0x60 && reg != 0x70) || value != (master[(MICS_FRAME + 0x40 * bank) / 4] & 0xff)) bad_port++;
	if (!bank_stuck) master[MICS_STATUS / 4] = (master[MICS_STATUS / 4] & ~1u) | bank;
}
static void
mwrite(uint32_t offset, uint32_t value)
{
	const bool third = offset >= 0x1300 && offset < 0x1400, frame = offset == MICS_FRAME || offset == MICS_FRAME + 0x40;

	if (!third && !frame) { bad_port++; return; }
	master[offset / 4] = value;
}
static uint32_t mread(uint32_t offset) { return master[offset / 4]; }
static void wait_us(uint32_t us) { now_us += us; }

static const struct wcd937x_mic_ops ops = { codec_change, codec_read, macro_change, macro_read, port, every, change_bank, mwrite, mread, wait_us };
static struct wcd937x_mic m;

static void
fresh(void)
{
	memset(codec, 0, sizeof(codec)); memset(slave, 0, sizeof(slave)); memset(macro, 0, sizeof(macro)); memset(master, 0, sizeof(master));
	deaf = bank_stuck = false; stuck_reg = 0; fail_at = writes = 0; now_us = 0;
	bad_codec = bad_macro = bad_port = 0; loud_too_soon = 0;
	codec[MICC_TX_CH2] = 0x20;              /* its input held, until let go */
	codec[MICC_REQ] = 0x01;
	codec[MICC_ANA_CLK] = 0x03; codec[MICC_DIG_CLK] = 0x0b;        /* headphones playing */
	codec[MICC_MICB3] = 36;
}

/* nothing of the microphone's left on, and the headphones' clocks as they were */
static bool
all_off(void)
{
	return (codec[MICC_MICB3] & 0xc0) == 0 && !(codec[MICC_TX_CH1] & 0x80) && !(codec[MICC_TX_CH2] & 0x80) &&
	       !(codec[MICC_TX_CH3] & 0x80) && codec[MICC_ANA_CLK] == 0x03 && (codec[MICC_DIG_CLK] & 0x9f) == 0x0b &&
	       !(macro[MICM_CTL / 4] & 0x30) && !(macro[MICM_MUX0_CFG1 / 4] & 3) && slave[0x220] == 0 && slave[0x230] == 0 &&
	       !(master[(0x1324) / 4] >> 24) && !(master[(0x1364) / 4] >> 24);
}

int
main(void)
{
	bool good, clean;
	int steps, wrong;

	fresh();
	CHECK("the microphone goes on", wcd937x_mic_on(&m, &ops));
	CHECK("... still muted", macro[MICM_CTL / 4] & 0x10);
	CHECK("... its supply's voltage kept (2.8 V)", (codec[MICC_MICB3] & 0x3f) == 36);
	CHECK("... the filter at 150 Hz while it settles", (macro[MICM_CFG0 / 4] & 0x60) == 0x40);
	CHECK("muted at 39 ms", wcd937x_mic_tick(&m, 39) && (macro[MICM_CTL / 4] & 0x10));
	CHECK("heard at 40 ms", wcd937x_mic_tick(&m, 40) && !(macro[MICM_CTL / 4] & 0x10));
	CHECK("its input held until 300 ms", codec[MICC_TX_CH2] & 0x20);
	CHECK("300 ms: let go, the filter as it was", wcd937x_mic_tick(&m, 300) && !(macro[MICM_CFG0 / 4] & 0x60) && (macro[MICM_SEC2 / 4] & 3) == 1);
	CHECK("THE WHOLE WAY FROM THE MICROPHONE TO THE DSP'S PORT IS OPEN", chain());
	steps = writes;
	CHECK("later looks write nothing", wcd937x_mic_tick(&m, 5000) && writes == steps);
	CHECK("both banks have the port", slave[0x220] == 1 && slave[0x230] == 1);
	wcd937x_mic_off(&m);
	CHECK("off: nothing left on, the headphones' clocks untouched", all_off());
	CHECK("... the bus back at 2 columns", (master[(MICS_FRAME + 0x40 * (master[MICS_STATUS / 4] & 1)) / 4] & 7) == 0);
	CHECK("off again does nothing", (steps = writes, wcd937x_mic_off(&m), writes == steps));
	CHECK("on a second time, from the other bank", wcd937x_mic_on(&m, &ops) && wcd937x_mic_tick(&m, 400) && chain());
	wcd937x_mic_off(&m);
	CHECK("no register that is not the microphone's", !bad_codec && !bad_macro && !bad_port);

	fresh(); bank_stuck = true;
	CHECK("a bus that does not change its bank: refused, and off", !wcd937x_mic_on(&m, &ops) && all_off());
	fresh(); deaf = true;
	CHECK("a codec that does not answer: refused", !wcd937x_mic_on(&m, &ops));
	fresh(); stuck_reg = MICC_MICB3;
	CHECK("a supply that stays off: refused, and off", !wcd937x_mic_on(&m, &ops) && all_off());
	fresh(); stuck_reg = MICC_CH2_SEL;
	CHECK("the wrong input: refused, and off", !wcd937x_mic_on(&m, &ops) && all_off());

	fresh(); (void)wcd937x_mic_on(&m, &ops); steps = writes;
	good = clean = true; wrong = 0;
	for (int n = 1; n <= steps; n++) {
		fresh(); fail_at = n;
		good = good && !wcd937x_mic_on(&m, &ops);
		if (!all_off()) { clean = false; wrong = n; }
	}
	printf("     (%d writes, each refused in its turn%s)\n", steps, wrong ? "; not clean after one" : "");
	CHECK("any one write refused: said, never `on'", good);
	CHECK("... and all of it is off again", clean);

	good = true;
	for (uint32_t mv = 0; mv < 4000; mv++) {
		const int v = wcd937x_bias_value(mv);

		good = good && (v < 0 || (v <= 0x3f && 1000 + v * 50 == (int)mv));
	}
	CHECK("a supply's value is its voltage, or refused", good && wcd937x_bias_value(2800) == 36);
	CHECK("... the Pixel 4a's as before (16, 34)", wcd937x_bias_value(1800) == 16 && wcd937x_bias_value(2700) == 34);
	good = true;
	for (unsigned adc = 0; adc < 256; adc++) good = good && wcd937x_plug_mv((uint8_t)adc, 2700) == (int)(adc * 125u * 2700u / 18000u);
	CHECK("the plug's voltage: the Pixel 4a's formula at 2.7 V", good);
	CHECK("... at 2.8 V 12.5 mV become 19.4", wcd937x_plug_mv(100, 2800) == 1944);
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed != 0;
}

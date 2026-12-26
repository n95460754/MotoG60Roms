/* Host test of drivers/backlight/wled_core.h with a model of the PM6150L's WLED: no phone, no kernel. */
#include <stdio.h>
#include <string.h>
#include "../drivers/backlight/wled_core.h"

static uint8_t ctrl[256], sink[256];
static uint32_t clock_us, shown, on_at_us;
static int bad_order, writes, fail_writes, deaf_reg = -1;
static struct { uint32_t level, us; bool lit; } seen[64];
static unsigned seen_n;

static bool rd(enum wled_block b, uint8_t r, uint8_t *v) { *v = b == WLED_CTRL ? ctrl[r] : sink[r]; return true; }
static void note(void)
{
	if (seen_n < 64) { seen[seen_n].level = shown; seen[seen_n].us = clock_us; seen[seen_n++].lit = ctrl[0x46] >> 7; }
}
static bool wr(enum wled_block b, uint8_t r, uint8_t v)
{
	uint8_t was = b == WLED_CTRL ? ctrl[r] : sink[r];

	writes++;
	if (fail_writes) { return false; }
	if (b == WLED_SINK && r == deaf_reg) { return true; }
	if (b == WLED_CTRL && r == 0x46) {
		if ((v & 0x80) && !(was & 0x80)) { if (ctrl[0xef] != 0) { bad_order++; } on_at_us = clock_us; }
		if (!(v & 0x80) && ctrl[0xef] != 3) { bad_order++; }
		if ((v ^ was) & 0x7f) { bad_order++; }
	}
	(b == WLED_CTRL ? ctrl : sink)[r] = v;
	if (b == WLED_SINK && r == 0x65 && v == 0 && was != 0) {
		unsigned m = was == 1 ? 0 : 1;
		shown = (uint32_t)(sink[0x54 + 16 * m] & 15) << 8 | sink[0x53 + 16 * m]; note();
	}
	if (b == WLED_CTRL && r == 0x46 && ((v ^ was) & 0x80)) { note(); }
	return true;
}
static void wait_us(uint32_t us) { clock_us += us; }
static const struct wled_bus bus = { rd, wr, wait_us };

static void bootloader(unsigned level, unsigned modulator)
{
	memset(ctrl, 0, sizeof(ctrl)); memset(sink, 0, sizeof(sink));
	ctrl[0x46] = 0x80; sink[0x46] = 0x70; sink[0x50] = sink[0x60] = 0x80;
	for (int n = 0; n < 3; n++) { sink[0x73 + 16 * n] = (uint8_t)modulator; }
	sink[0x53 + 16 * modulator] = (uint8_t)level; sink[0x54 + 16 * modulator] = (uint8_t)(level >> 8);
	shown = level; clock_us = 0; seen_n = 0; bad_order = writes = fail_writes = 0; deaf_reg = -1;
}
static int tests, failed;
#define OK(c, what) do { tests++; if (!(c)) { failed++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while (0)

int main(void)
{
	struct wled w;
	unsigned allowed = 0;

	bootloader(2047, 0);
	OK(wled_look(&w, &bus, 27, 4095) && w.now == 2047 && w.strings == 7 && w.modulator == 0, "the phone's own state is taken");
	OK(writes == 0, "a look writes nothing");
	OK(wled_set(&w, 4095) && shown == 4095 && seen[0].level == 2048 && seen[1].us - seen[0].us == 6000, "2047 up: waits at 2048");
	OK(wled_set(&w, 27) && shown == 27 && seen[seen_n - 1].us == seen[seen_n - 2].us, "down: at once");
	seen_n = 0;
	OK(wled_set(&w, 4095) && seen_n == 3 && seen[0].level == 255 && seen[1].level == 2048 && seen[2].level == 4095 &&
	    seen[1].us - seen[0].us == 5000 && seen[2].us - seen[1].us == 6000, "27 to full: 255, 5 ms, 2048, 6 ms, full");
	OK(wled_set(&w, 100000) && shown == 4095, "above the most: the most");
	OK(wled_set(&w, 1) && shown == 27, "below the least: the least");
	seen_n = 0;
	OK(wled_set(&w, 255) && seen_n == 1, "to a step's own level: directly");
	OK(wled_set(&w, 0) && !(ctrl[0x46] & 0x80) && bad_order == 0, "off");
	seen_n = 0;
	OK(wled_set(&w, 2047) && (ctrl[0x46] & 0x80) && shown == 2047 && bad_order == 0, "on again");
	OK(seen[0].level == 255 && !seen[0].lit && seen[1].lit && seen[1].level == 255, "lit at 255 first");
	OK(seen[seen_n - 1].us - on_at_us >= 10000, "the soft start is waited for");
	wled_set(&w, 0); seen_n = 0;
	OK(wled_set(&w, 40) && shown == 40 && (ctrl[0x46] & 0x80) && seen[0].level == 40, "on at a low level");

	bootloader(500, 1);
	OK(wled_look(&w, &bus, 27, 4095) && w.modulator == 1 && w.now == 500 && wled_set(&w, 600) && shown == 600 &&
	    sink[0x53] == 0, "modulator B");
	bootloader(500, 0); ctrl[0x46] = 0;
	OK(!wled_look(&w, &bus, 27, 4095) && !wled_set(&w, 600) && writes == 0, "not lit by the bootloader: left alone");
	bootloader(500, 0); sink[0x52] = 1;
	OK(!wled_look(&w, &bus, 27, 4095), "not 12 bits: left alone");
	bootloader(500, 0); sink[0x83] = 1;
	OK(!wled_look(&w, &bus, 27, 4095), "strings on two modulators: left alone");
	bootloader(500, 0); ctrl[0x08] = 2;
	OK(!wled_look(&w, &bus, 27, 4095), "a fault at the start: left alone");
	bootloader(500, 0);
	OK(!wled_look(&w, &bus, 27, 5000) && !wled_look(&w, &bus, 1, 4095) && !wled_look(&w, &bus, 9, 9), "bad limits refused");
	bootloader(500, 0); wled_look(&w, &bus, 27, 4095); ctrl[0x08] = 4;
	OK(!wled_set(&w, 600) && !(ctrl[0x46] & 0x80) && bad_order == 0, "a short: switched off");
	ctrl[0x08] = 0; writes = 0;
	OK(!wled_set(&w, 600) && writes == 0, "... and stays off");
	bootloader(500, 0); wled_look(&w, &bus, 27, 4095); deaf_reg = 0x53;
	OK(!wled_set(&w, 601) && w.stopped != 0, "a brightness that does not read back stops it");
	bootloader(500, 0); wled_look(&w, &bus, 27, 4095); fail_writes = 1;
	OK(!wled_set(&w, 600) && writes == 1, "a failed write stops it");
	for (int b = 0; b < 2; b++) { for (int r = 0; r < 256; r++) { allowed += wled_may_write((enum wled_block)b, (uint8_t)r); } }
	OK(allowed == 8, "eight registers may be written, no more");
	OK(!wled_may_write(WLED_CTRL, 0x4d) && !wled_may_write(WLED_CTRL, 0x4e) && !wled_may_write(WLED_SINK, 0x46), "no limits, no strings");
	printf("wled: %d of %d ok\n", tests - failed, tests);
	return failed != 0;
}

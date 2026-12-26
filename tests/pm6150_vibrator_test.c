/*
 * drivers/haptic/pm6150_vibrator_core.h against a model of the PM6150's vibrator supply. The model is made from Motorola's
 * driver, not from a chip: what both have wrong is not found here.
 */
#include <stdio.h>
#include <string.h>
#include "../drivers/haptic/pm6150_vibrator_core.h"

static int failed;
#define CHECK(what, ok) do { bool ok_ = (ok); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); failed += !ok_; } while (0)

static uint8_t reg[256];
static bool never_ready, stuck, deaf, latched;  /* latched: the voltage is taken with its high byte only */
static uint8_t stuck_reg;
static unsigned bad_writes, off_fails, live_mv, highest_mv;
static uint64_t now;

static void
model(void)
{
	bool on = reg[VIB_ENABLE] & VIB_ON;

	reg[VIB_STATUS] = on && !never_ready ? VIB_READY : 0;
	if (on && live_mv > highest_mv) highest_mv = live_mv;
}
static bool rd(uint8_t r, uint8_t *v) { model(); *v = reg[r]; return !deaf; }
static bool
wr(uint8_t r, uint8_t v)
{
	if (r != 0x40 && r != 0x41 && r != 0x46) bad_writes++;
	if (deaf) return false;
	if (r == VIB_ENABLE && !(v & VIB_ON) && off_fails) { off_fails--; return true; }
	if (!(stuck && r == stuck_reg)) reg[r] = v;
	if (!latched || r == VIB_VOLTAGE_HIGH) live_mv = reg[0x40] | reg[0x41] << 8;
	model();
	return true;
}
static void wait(uint32_t us) { (void)us; }
static const struct vib_bus bus = { rd, wr, wait };
static struct vib v;

static bool
fresh(void)
{
	memset(reg, 0, sizeof(reg));
	never_ready = stuck = deaf = latched = false;
	off_fails = live_mv = highest_mv = 0;
	return vib_init(&v, &bus, 3000, 3544);
}
static bool is_on(void) { return reg[VIB_ENABLE] & VIB_ON; }

static struct vib_heard h;
static struct vib_service s;
static unsigned starts, stops;
static uint64_t on_since, longest;
/* Darwin's side: loud from `from' to `to' (a write each 5 ms), silence otherwise; the service every 4 ms */
static void
run(uint64_t until, uint64_t from, uint64_t to)
{
	for (; now < until; now += 1000) {
		if (now % 5000 == 0) {
			if (now >= from && now < to) {
				if (h.loud_us == 0 || h.quiet_us > h.loud_us) h.onset_us = now;
				h.loud_us = now;
			} else {
				h.quiet_us = now;
			}
		}
		if (now % 4000 == 0) {
			switch (vib_next(&s, &h, now)) {
			case VIB_START: starts++; on_since = now; vib_start(&v); break;
			case VIB_SETTLE: vib_settle(&v); break;
			case VIB_STOP: stops++; if (now - on_since > longest) longest = now - on_since; vib_stop(&v); break;
			case VIB_NOTHING: break;
			}
		}
	}
}
static void again(void) { fresh(); memset(&h, 0, sizeof h); s = (struct vib_service){ .tap_us = VIB_TAP_MS * 1000 }; starts = stops = 0; longest = 0; now = 1000000; }

int
main(void)
{
	CHECK("the board's voltages are taken", fresh() && v.mv == 3000 && v.overdrive_mv == 3544);
	CHECK("voltages go up to a step of 8 mV", vib_step_mv(1505) == 1512 && vib_step_mv(3001) == 3008);
	CHECK("voltages outside the supply's range are refused", vib_step_mv(1400) == 0 && vib_step_mv(3545) == 0 &&
	    !vib_init(&v, &bus, 3000, 5000) && !vib_start(&v) && !is_on());
	CHECK("no overdrive below the running voltage", !vib_init(&v, &bus, 3000, 2000));

	fresh();
	CHECK("a start: on, at 3544 mV", vib_start(&v) && is_on() && live_mv == 3544);
	CHECK("then 3000 mV", vib_settle(&v) && is_on() && live_mv == 3000 && highest_mv == 3544);
	CHECK("and off", vib_stop(&v) && !is_on());
	fresh(); latched = true;
	CHECK("the same if the voltage is taken with its high byte", vib_start(&v) && live_mv == 3544 && vib_settle(&v) && live_mv == 3000 &&
	    highest_mv == 3544 && vib_stop(&v));

	fresh(); never_ready = true;
	CHECK("a supply that does not come up is switched off, and not tried again", !vib_start(&v) && !is_on() && v.broken && !vib_start(&v));
	fresh(); stuck = true; stuck_reg = VIB_VOLTAGE_LOW;
	CHECK("a voltage that does not read back: never on", !vib_start(&v) && !is_on() && v.broken);
	fresh(); vib_start(&v); stuck = true; stuck_reg = VIB_VOLTAGE_HIGH;
	CHECK("stuck at the overdrive voltage: off", !vib_settle(&v) && !is_on() && v.broken);
	fresh(); vib_start(&v); off_fails = 3;
	CHECK("off is tried again until it is off", vib_stop(&v) && !is_on());
	fresh(); vib_start(&v); vib_fail(&v, "a test");
	CHECK("off works after a failure too", vib_stop(&v) && !is_on());
	fresh(); reg[VIB_ENABLE] = VIB_ON;
	CHECK("a motor somebody else runs is left alone", !vib_start(&v) && is_on());
	fresh(); deaf = true;
	CHECK("a power chip that does not answer", !vib_start(&v) && v.broken);
	fresh();
	CHECK("no other register can be written", !vib_put(&v, 0x47, 1) && v.broken);

	again(); run(1500000, 1100000, 1110000);
	CHECK("a tap: once, 50 to 54 ms", starts == 1 && stops == 1 && longest >= 50000 && longest <= 54000 && !is_on());
	again(); run(1900000, 1100000, 1500000);
	CHECK("a vibration lasts as long as Darwin's", starts == 1 && stops == 1 && longest >= 390000 && longest <= 440000 && live_mv == 3000);
	again(); run(9000000, 1100000, 8000000);
	CHECK("no run is longer than a second, whatever Darwin plays", longest >= 1000000 && longest <= 1004000 && s.capped == 1 && !is_on());
	run(9500000, 9100000, 9110000);
	CHECK("and the next one is played", starts == 2 && !is_on());
	again(); run(1400000, 0, 0);
	CHECK("silence plays nothing", starts == 0);
	CHECK("not one write outside the three registers", bad_writes == 0);
	printf("%s\n", failed ? "FAILED" : "all ok");
	return failed != 0;
}

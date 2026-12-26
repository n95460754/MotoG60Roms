/* Host test of drivers/battery/pm6150_battery_core.h: the curves and the charging limits, no phone, no kernel. */
#include <stdio.h>
#include <string.h>
#include "../drivers/battery/pm6150_battery_core.h"
static int tests, failed;
#define OK(c, what) do { tests++; if (!(c)) { failed++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while (0)
static unsigned at(const struct battery_profile *p, int tenths, unsigned mv)
{
	struct battery_charge c = { .zone = -1 };
	return battery_may_take(p, &c, tenths, mv);
}
int main(void)
{
	const struct battery_profile *g = &battery_profiles[1];
	struct battery_charge c = { .zone = -1 };
	bool rising = true, never_more = true;

	OK(strcmp(battery_profiles[0].name, "sunfish") == 0 && strcmp(g->name, "hanoip") == 0, "the profiles' order is the board tool's");
	OK(battery_percents[0] == 0 && battery_percents[55] == 100, "the percentages' ends");
	for (unsigned p = 0; p < BATTERY_PROFILES; p++) {
		for (unsigned i = 1; i < BATTERY_POINTS; i++) {
			rising &= battery_profiles[p].charge_mv[i] > battery_profiles[p].charge_mv[i - 1] &&
			    battery_profiles[p].discharge_mv[i] > battery_profiles[p].discharge_mv[i - 1] &&
			    battery_percents[i] > battery_percents[i - 1];
		}
	}
	OK(rising, "every curve rises");
	OK(g->charge_mv[55] <= 4450 && g->discharge_mv[55] <= 4450, "no curve goes above the cell's 4450 mV");
	OK(battery_percent_at(g->charge_mv, 2000) == 0 && battery_percent_at(g->charge_mv, 4600) == 100, "off the curve");
	OK(battery_percent_at(g->discharge_mv, g->discharge_mv[30]) == battery_percents[30], "on a point");
	OK(at(g, 250, 3900) == 3600 && at(g, 250, 4440) == 3600, "25 C: 3600 mA");
	OK(at(g, 120, 4300) == 3000, "12 C: 3000 mA");
	OK(at(g, 50, 4000) == 3000 && at(g, 50, 4150) == 1150 && at(g, 50, 4300) == 1150, "5 C: 3000, then 1150 mA from 4150 mV");
	OK(at(g, -1, 3800) == 0 && at(g, -150, 3800) == 0, "below 0 C: nothing");
	OK(at(g, 450, 4000) == 3000 && at(g, 500, 4150) == 0, "45 to 60 C: 3000 mA, nothing from 4150 mV");
	OK(at(g, 600, 3800) == 0 && at(g, 900, 3800) == 0, "from 60 C: nothing");
	OK(at(g, BATTERY_UNKNOWN, 3800) == 1000, "no temperature: 1000 mA");
	OK(battery_may_take(g, &c, 440, 4000) == 3600 && battery_may_take(g, &c, 450, 4000) == 3000, "warmer: less at once");
	OK(battery_may_take(g, &c, 440, 4000) == 3000 && battery_may_take(g, &c, 429, 4000) == 3600, "cooler: more 2 C later");
	OK(battery_may_take(g, &c, 600, 4000) == 0 && battery_may_take(g, &c, 590, 4000) == 0 &&
	    battery_may_take(g, &c, 579, 4000) == 3000, "back from the heat 2 C later");
	OK(battery_may_take(g, &c, 500, 4150) == 0 && battery_may_take(g, &c, 500, 4100) == 0 &&
	    battery_may_take(g, &c, 500, 4040) == 3000, "the knee: back 100 mV lower");
	c.zone = -1; c.past_knee = false;
	OK(battery_may_take(g, &c, -10, 3800) == 0 && battery_may_take(g, &c, 10, 3800) == 0 &&
	    battery_may_take(g, &c, 20, 3800) == 3000, "back from the cold 2 C later");
	for (int t = -400; t < 1200; t += 3) {
		for (unsigned mv = 3000; mv < 4600; mv += 25) {
			const unsigned ma = at(g, t, mv);
			never_more &= ma <= 3600 && (t >= 0 || ma == 0) && (t < 600 || ma == 0);
		}
	}
	OK(never_more, "never more than 3600 mA, nothing outside 0 to 60 C");
	printf("battery: %d of %d ok\n", tests - failed, tests);
	return failed != 0;
}

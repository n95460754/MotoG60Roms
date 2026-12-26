/*
 * What differs from one phone to the next in reading and charging its battery on a PM6150 (board/pm6150_battery.c): the
 * cell's curves and its limits. Nothing of the kernel's here: the host test compiles this same file.
 */
#ifndef _HAKIOS_PM6150_BATTERY_CORE_H
#define _HAKIOS_PM6150_BATTERY_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define BATTERY_POINTS          56
#define BATTERY_ZONES           5
#define BATTERY_UNKNOWN         (-2730)         /* tenths of a degree: no reading */

/* what may go into the battery below `below' degrees (and from the zone before it on) */
struct battery_zone {
	int8_t below;
	uint16_t knee_mv;                       /* from here on `after_ma' instead of `most_ma'; 0: no such knee */
	uint16_t most_ma, after_ma;
};

struct battery_profile {
	const char *name;
	uint16_t capacity_mah;
	uint16_t resistance_mohm;               /* the voltage's sag under load */
	uint16_t resistance_charge_mohm;        /* ... and its rise while charging */
	bool case_sensor;                       /* the PM6150L's channel 0x55 is on the case, its pin to be freed (the Pixel 4a) */
	uint8_t zones_n;                        /* 0: charging is left to the charger's own temperature limits */
	struct battery_zone zones[BATTERY_ZONES];
	uint16_t charge_mv[BATTERY_POINTS], discharge_mv[BATTERY_POINTS];       /* for battery_percents[] */
};

static const uint8_t battery_percents[BATTERY_POINTS] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 16,
	18, 20, 22, 24, 26, 28, 30, 32, 34, 36, 38, 40, 42, 44,
	46, 48, 50, 52, 54, 56, 58, 60, 62, 64, 66, 68, 70, 72,
	74, 76, 78, 80, 82, 84, 86, 88, 90, 92, 94, 96, 98, 100,
};

static const struct battery_profile battery_profiles[] = {
	{       /* 0: the Pixel 4a; its resistances were measured on the phone (board/pm6150_battery.c says how) */
		.name = "sunfish", .capacity_mah = 3140, .resistance_mohm = 250, .resistance_charge_mohm = 300,
		.case_sensor = true,
		.charge_mv = {
			3000, 3377, 3499, 3578, 3636, 3679, 3699, 3703, 3705, 3706, 3709, 3719, 3736, 3752,
			3766, 3778, 3789, 3797, 3802, 3806, 3811, 3815, 3820, 3826, 3833, 3840, 3848, 3858,
			3868, 3878, 3888, 3902, 3926, 3953, 3973, 3990, 4007, 4025, 4044, 4064, 4085, 4107,
			4129, 4152, 4176, 4200, 4224, 4249, 4274, 4299, 4323, 4346, 4368, 4390, 4412, 4437,
		},
		.discharge_mv = {
			2790, 3340, 3466, 3548, 3609, 3655, 3677, 3683, 3685, 3687, 3688, 3693, 3709, 3723,
			3736, 3744, 3753, 3762, 3770, 3777, 3784, 3790, 3797, 3804, 3811, 3819, 3828, 3838,
			3848, 3860, 3873, 3887, 3906, 3930, 3954, 3974, 3994, 4013, 4032, 4052, 4073, 4095,
			4117, 4140, 4164, 4188, 4212, 4236, 4261, 4285, 4309, 4332, 4354, 4378, 4404, 4434,
		},
	},
	{
		/*
		 * 1: the Moto G60. Capacity and curves: its device tree's qcom,ATL466271_6000mAh, pc-temp-v1 and -v2 at 25 C.
		 * There are packs of a second maker (Sunwoda), which the phone tells apart by a serial number not read here;
		 * their curves are within 29 mV of these.
		 * The resistances are NOT MEASURED. They err to the side that says too little rather than too much: low while
		 * discharging, high while charging (a percentage too high ends in a phone that goes off without warning).
		 * The zones: qcom,mmi-temp-zones, but nothing at all below 0 C, where Motorola still allows 1164 mA.
		 */
		.name = "hanoip", .capacity_mah = 6000, .resistance_mohm = 100, .resistance_charge_mohm = 300,
		.zones_n = 5,
		.zones = {
			{ 0, 0, 0, 0 }, { 10, 4200, 3000, 1150 }, { 15, 0, 3000, 3000 }, { 45, 0, 3600, 3600 },
			{ 60, 4200, 3000, 0 },
		},
		.charge_mv = {
			3000, 3384, 3505, 3583, 3641, 3682, 3701, 3704, 3706, 3708, 3711, 3723, 3740, 3756,
			3769, 3781, 3791, 3799, 3805, 3809, 3814, 3818, 3823, 3828, 3835, 3842, 3851, 3860,
			3869, 3879, 3890, 3902, 3919, 3946, 3973, 3992, 4007, 4024, 4043, 4063, 4084, 4106,
			4128, 4151, 4175, 4199, 4223, 4248, 4273, 4297, 4321, 4344, 4367, 4389, 4414, 4446,
		},
		.discharge_mv = {
			2834, 3304, 3445, 3535, 3600, 3649, 3675, 3682, 3685, 3687, 3689, 3694, 3710, 3723,
			3736, 3745, 3752, 3760, 3769, 3776, 3784, 3791, 3797, 3804, 3811, 3819, 3828, 3838,
			3848, 3860, 3872, 3887, 3909, 3932, 3953, 3974, 3994, 4013, 4032, 4052, 4073, 4095,
			4117, 4140, 4164, 4188, 4212, 4237, 4261, 4286, 4310, 4332, 4354, 4380, 4411, 4446,
		},
	},
};
#define BATTERY_PROFILES        (sizeof(battery_profiles) / sizeof(battery_profiles[0]))

/* A curve, between its points. */
static inline unsigned
battery_percent_at(const uint16_t *curve, unsigned mv)
{
	if (mv <= curve[0]) {
		return battery_percents[0];
	}
	for (unsigned i = 1; i < BATTERY_POINTS; i++) {
		if (mv <= curve[i]) {
			const unsigned low = curve[i - 1], high = curve[i];

			return battery_percents[i - 1] + (battery_percents[i] - battery_percents[i - 1]) * (mv - low) / (high - low);
		}
	}
	return 100;
}

/*
 * The current the battery may be given now, mA; 0: none. The zone changes 2 C later on the way to a larger current than
 * on the way to a smaller one, the knee 100 mV later on the way back. No temperature: BATTERY_BLIND_MA, for as long as
 * there is none. Only a limit: the charger's own (JEITA) stay as the bootloader set them.
 */
#define BATTERY_BLIND_MA        1000
#define BATTERY_ZONE_HYSTERESIS 20
#define BATTERY_KNEE_EARLY_MV   50              /* Motorola's HYST_STEP_MV */
#define BATTERY_KNEE_BACK_MV    150

struct battery_charge {
	int8_t zone;                            /* -1: not known yet; zones_n: hotter than the last */
	bool past_knee;
};

static inline unsigned
battery_zone_of(const struct battery_profile *p, int tenths)
{
	unsigned z = 0;

	while (z < p->zones_n && tenths >= p->zones[z].below * 10) {
		z++;
	}
	return z;
}

static inline unsigned
battery_zone_ma(const struct battery_profile *p, unsigned zone)
{
	return zone < p->zones_n ? p->zones[zone].most_ma : 0;
}

static inline unsigned
battery_may_take(const struct battery_profile *p, struct battery_charge *c, int tenths, unsigned mv)
{
	const struct battery_zone *zone;
	unsigned now;

	if (tenths <= BATTERY_UNKNOWN) {
		return BATTERY_BLIND_MA;
	}
	now = battery_zone_of(p, tenths);
	if (c->zone < 0) {
		c->zone = (int8_t)now;
	} else if (now != (unsigned)c->zone) {
		const bool up = now > (unsigned)c->zone;
		const unsigned later = battery_zone_of(p, up ? tenths - BATTERY_ZONE_HYSTERESIS : tenths + BATTERY_ZONE_HYSTERESIS);

		/* to less at once; to more only once it is clearly there */
		if (battery_zone_ma(p, now) <= battery_zone_ma(p, (unsigned)c->zone) || later == now) {
			c->zone = (int8_t)now;
			c->past_knee = false;
		}
	}
	if ((unsigned)c->zone >= p->zones_n) {
		return 0;
	}
	zone = &p->zones[c->zone];
	if (zone->knee_mv == 0) {
		return zone->most_ma;
	}
	if (mv + BATTERY_KNEE_EARLY_MV >= zone->knee_mv) {
		c->past_knee = true;
	} else if (mv + BATTERY_KNEE_BACK_MV < zone->knee_mv) {
		c->past_knee = false;
	}
	return c->past_knee ? zone->after_ma : zone->most_ma;
}

#endif /* _HAKIOS_PM6150_BATTERY_CORE_H */

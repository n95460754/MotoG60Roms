/*
 * The speeds of the Adreno 618's 3D core, the rail level each is asked for with, and how far each chip may go: the part of
 * adreno_a618.c that knows no hardware.
 *
 * An index is what adreno_speed= and the sysctl kern.hakios.gpu_speed take. 0 is "off", as Linux and the vendor's driver
 * have it. The levels are RPMh's, without the +1 of the dt-bindings.
 *
 *   1 to 8   as the Pixel 4a's driver has them (msm-4.14 gpucc-sdmmagpie.c, rate_max over vdd_gx_corner): run on that phone.
 *            Motorola's kernel asks for the same level or a lower one at each of them: these are kept, the safe side.
 *   9, 10    the Moto G60's device tree offers 800 and 825 MHz to the chips sold for it (qcom,gpu-pwrlevels-0, -1 and -4).
 *            Motorola's gpucc-sdmmagpie.c: 800 at NOM_L1, 825 at TURBO_L1. 800 is asked for at TURBO here: 700 already is,
 *            and a higher speed must not get less. NOT YET RUN on any phone.
 *
 * What is asked for at the start is 565 MHz, which every chip of the kind is sold for; more only when told to.
 */
#ifndef ADRENO_A618_SPEEDS_H
#define ADRENO_A618_SPEEDS_H

#include <stdint.h>

static const struct {
	uint32_t khz, level;
} gpu_speeds[] = {
	{ 0, 0 }, { 180000, 48 }, { 267000, 64 }, { 355000, 128 }, { 430000, 192 }, { 565000, 256 },
	{ 610000, 320 }, { 650000, 320 }, { 700000, 384 }, { 800000, 384 }, { 825000, 416 },
};
#define GPU_SPEEDS              ((uint32_t)(sizeof(gpu_speeds) / sizeof(gpu_speeds[0])))
#define GPU_SPEED_NOM           5u              /* 565 MHz: every bin has it */

/* The fastest a chip may go, by the speed bin in its fuses (qcom,speed-bin); a bin not known: what all of them have. */
static inline uint32_t
gpu_speed_most(uint32_t bin)
{
	switch (bin) {
	case 0:
	case 172:
		return 10;
	case 167:
		return 9;
	case 146:
		return 8;
	case 128:
		return 6;
	default:
		return GPU_SPEED_NOM;
	}
}

#endif

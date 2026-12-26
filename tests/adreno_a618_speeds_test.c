/*
 * drivers/gpu/adreno_a618_speeds.h against the Moto G60's device tree (qcom,gpu-pwrlevel-bins, the same in EVT1, DVT1 and
 * DVT2) and Motorola's gpucc-sdmmagpie.c, both copied here by hand.
 */
#include <stdio.h>
#include "../drivers/gpu/adreno_a618_speeds.h"

static int failed;
#define CHECK(what, ok) do { int ok_ = (ok); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); failed += !ok_; } while (0)

/* the fastest of qcom,gpu-pwrlevels-N, MHz */
static const struct { uint32_t bin, mhz; } tree[] = { { 0, 825 }, { 0xac, 825 }, { 0xa7, 800 }, { 0x92, 700 }, { 0x80, 610 } };
/* rate_max: up to this many MHz at this level */
static const struct { uint32_t mhz, level; } motorola[] = { { 355, 48 }, { 430, 128 }, { 565, 192 }, { 650, 256 }, { 800, 320 }, { 825, 416 } };
/* every step of the tree's lists */
static const uint32_t steps[] = { 180, 267, 355, 430, 565, 610, 650, 700, 800, 825 };

int
main(void)
{
	int ok = 1;

	for (unsigned i = 0; i < 5; i++) ok &= gpu_speeds[gpu_speed_most(tree[i].bin)].khz == tree[i].mhz * 1000;
	CHECK("each chip's fastest is the device tree's", ok);
	ok = 1;
	for (uint32_t bin = 0; bin < 256; bin++) {
		int known = 0;
		for (unsigned i = 0; i < 5; i++) known |= tree[i].bin == bin;
		ok &= gpu_speed_most(bin) < GPU_SPEEDS && (known || gpu_speeds[gpu_speed_most(bin)].khz == 565000);
	}
	CHECK("a chip not known gets 565 MHz, and none past the table", ok);
	ok = GPU_SPEEDS == 11;
	for (unsigned i = 0; i < 10; i++) ok &= gpu_speeds[i + 1].khz == steps[i] * 1000;
	CHECK("the speeds are the tree's, in order", ok);
	ok = 1;
	for (uint32_t i = 1; i < GPU_SPEEDS; i++) {
		uint32_t least = 0;
		for (int k = 5; k >= 0; k--) if (gpu_speeds[i].khz <= motorola[k].mhz * 1000) least = motorola[k].level;
		ok &= least != 0 && gpu_speeds[i].level >= least;
	}
	CHECK("no speed gets less than Motorola gives it", ok);
	ok = 1;
	for (uint32_t i = 1; i < GPU_SPEEDS; i++) ok &= gpu_speeds[i].level >= gpu_speeds[i - 1].level && gpu_speeds[i].khz > gpu_speeds[i - 1].khz;
	CHECK("a higher speed never gets less than a lower one", ok);
	CHECK("565 MHz at the start", gpu_speeds[GPU_SPEED_NOM].khz == 565000 && gpu_speeds[GPU_SPEED_NOM].level == 256);
	CHECK("the table fits the GMU's message (16 levels)", GPU_SPEEDS <= 16);
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed != 0;
}

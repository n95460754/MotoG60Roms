/*
 * The Moto G60's four cameras, a look only, for a board that lists "camera-look": board/camera.c hands cam=N over to
 * this file. NO PICTURES: what a sensor has to be told to make one (hundreds of registers) is known to its maker and to
 * Motorola's closed libraries, not to any source this was written from.
 *
 *   cam=1        cam_after seconds (default 20) after the start, each sensor in turn: powered up, who answers on its
 *                bus and what its number registers say, powered down
 *   cam_sensor=N (0 to 3) that one only
 *
 * Wiring: qcom,cam-sensor@0 to @3 of the phone's device tree, the same in its three board revisions but for one supply
 * of the front camera. Their I/O supply (L13A, 1.8 V) is the display's too: on already, and never touched here.
 *
 * NOT YET RUN ON A PHONE.
 */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "log.h"

static volatile bool leaving;

HAKIOS_DEFINE_SAY(!leaving && ml_get_interrupts_enabled())

#include "mmio.h"
#include "time.h"
#include "camera_look_core.h"

void hakios_camera_look_init(void);
void hakios_camera_look_quiesce(void);
extern int hakios_rpmh_vreg_set(const char *res, unsigned mv);
extern int hakios_rpmh_vreg_off(const char *res);

static const struct look_sensor sensors[] = {
	{ "rear main", 17, 18, 0, 13, 23, "ldoa6", 1056, { 72, LOOK_NO_PIN, LOOK_NO_PIN } },
	{ "front", 27, 28, 2, 15, 25, NULL, 0, { 65, 93, 33 } },
	{ "rear depth", 19, 20, 3, 16, 26, NULL, 0, { 46, 64, LOOK_NO_PIN } },
	{ "rear wide", 19, 20, 1, 14, 24, NULL, 0, { 46, 33, 64 } },
};
#define SENSORS                 (sizeof(sensors) / sizeof(sensors[0]))

/* pinctrl-sdmmagpie.c: which part of the pin controller a pin's registers are in, 0x1000 a pin */
#define TLMM_NORTH              0x03900000UL
#define TLMM_SOUTH              0x03d00000UL
#define PIN_CONFIG              0x0             /* [1:0] pull (3 up), [5:2] function, [8:6] strength, [9] output */
#define PIN_VALUE               0x4             /* [0] in, [1] out */
#define PIN_PULL_UP             3u
#define PIN_OUTPUT              (1u << 9)

/* camcc-sdmmagpie.c: MCLKn's root (command, +4 configuration) and branch; titan_top_gdsc; gcc_camera_ahb_clk */
#define CAMCC                   0x0ad00000UL
#define MCLK_ROOT(n)            (0x5004u + 0x20u * (n))
#define MCLK_BRANCH(n)          (0x501cu + 0x20u * (n))
#define TITAN_GDSC              0xc1c4u
#define GCC_CAMERA_AHB          0xb008u

static vm_offset_t camcc;
static uint8_t only = 0xff;
static const struct look_sensor *volatile at_work;

static volatile uint32_t *
pin_at(uint8_t pin)
{
	static struct { uint8_t pin; vm_offset_t at; } mapped[24];
	static unsigned n;
	const vm_offset_t where = (pin == 46 || pin == 33 || pin == 64 || pin == 65 || pin == 72 || pin == 93 ? TLMM_NORTH :
	    TLMM_SOUTH) + 0x1000UL * pin;

	for (unsigned i = 0; i < n; i++) {
		if (mapped[i].pin == pin) {
			return (volatile uint32_t *)mapped[i].at;
		}
	}
	if (leaving || n == sizeof(mapped) / sizeof(mapped[0])) {
		return NULL;
	}
	mapped[n].pin = pin;
	mapped[n].at = ml_io_map(where, 0x1000);
	return (volatile uint32_t *)mapped[n++].at;
}

static void
pin_set(uint8_t pin, uint32_t config, uint32_t value)
{
	volatile uint32_t *p = pin_at(pin);

	if (p != NULL) {
		p[PIN_VALUE / 4] = value;
		p[PIN_CONFIG / 4] = config;
		__asm__ volatile ("dsb sy" ::: "memory");
	}
}

static void
line(uint8_t pin, bool release)
{
	pin_set(pin, release ? PIN_PULL_UP : PIN_OUTPUT, 0);
	spin_us(4);
}

static bool
sense(uint8_t pin)
{
	volatile uint32_t *p = pin_at(pin);

	return p != NULL && (p[PIN_VALUE / 4] & 1u);
}

static void
drive(uint8_t pin, bool high)
{
	pin_set(pin, PIN_OUTPUT, high ? 2 : 0);
}

static bool
rail(const char *name, uint16_t mv)
{
	if (leaving) {
		return false;                   /* (its lock may be held by somebody stopped) */
	}
	return (mv != 0 ? hakios_rpmh_vreg_set(name, mv) : hakios_rpmh_vreg_off(name)) == 0;
}

/* the crystal's 19.2 MHz: every sensor runs its registers on it, and no PLL is needed */
static bool
clock(uint8_t n, uint8_t pin, bool on)
{
	const vm_offset_t root = camcc + MCLK_ROOT(n), branch = camcc + MCLK_BRANCH(n), power = camcc + TITAN_GDSC;

	if (!on) {
		wr(branch, rd(branch) & ~1u);
		pin_set(pin, 1, 0);             /* an input, pulled down */
		wr(power, rd(power) | 1u);
		return true;
	}
	wr(power, rd(power) & ~1u);
	for (int i = 0; i < 100 && !(rd(power) & 0x80000000u); i++) {
		spin_us(100);
	}
	if (!(rd(power) & 0x80000000u)) {
		say("camera: the camera block's power does not come on\n");
		return false;
	}
	wr(root + 4, (rd(root + 4) & ~0x37ffu) | 1u);
	wr(root, rd(root) | 1u);
	for (int i = 0; i < 100 && (rd(root) & 1u); i++) {
		spin_us(100);
	}
	wr(branch, rd(branch) | 1u);
	for (int i = 0; i < 100 && (rd(branch) & 0x80000000u); i++) {
		spin_us(100);
	}
	if ((rd(root) & 1u) || (rd(branch) & 0x80000000u)) {
		say("camera: MCLK%u does not run\n", n);
		return false;
	}
	pin_set(pin, 1u << 2 | 2u << 6, 0);     /* function 1 "cam_mclk", 6 mA, no pull */
	return true;
}

static const struct look_bus bus = {
	.line = line, .sense = sense, .drive = drive, .rail = rail, .clock = clock, .wait_us = spin_us,
};

static void
look_thread(__unused void *argument, __unused wait_result_t result)
{
	uint32_t after = 20;
	vm_offset_t gcc;

	(void)PE_parse_boot_argn("cam_after", &after, sizeof(after));
	sleep_ms((after > 600 ? 600 : after) * 1000);
	gcc = ml_io_map(hakios_board()->clocks.gcc + (GCC_CAMERA_AHB & ~0xfffu), 0x1000);
	camcc = ml_io_map(CAMCC, 0x10000);
	if (gcc == 0 || camcc == 0 || (rd(gcc + (GCC_CAMERA_AHB & 0xfff)) & 0x80000001u) != 1u) {
		say("camera: the camera clock controller's bus clock is off: nothing touched\n");
		thread_terminate(current_thread());
		return;
	}
	for (unsigned i = 0; i < SENSORS && !leaving; i++) {
		struct look_found found[LOOK_FOUND_MOST];
		int n;

		if (only < SENSORS && only != i) {
			continue;
		}
		at_work = &sensors[i];
		n = look_at(&bus, &sensors[i], found);
		at_work = NULL;
		say("camera: %u, %s: %s\n", i, sensors[i].name, n < 0 ? "NOT POWERED UP, or its bus is held low" :
		    n == 0 ? "nobody answers" : "answers:");
		for (int f = 0; f < n; f++) {
			const struct look_found *a = &found[f];

			if (!look_is_sensor(a->address)) {
				say("camera:    %#04x (not a sensor's address: not asked anything)\n", a->address);
				continue;
			}
			say("camera:    %#04x: 0x0000 %02x%02x, 0x300a %02x%02x%02x%s, 0x02 %02x%02x%s\n", a->address,
			    a->samsung[0], a->samsung[1], a->omnivision[0], a->omnivision[1], a->omnivision[2],
			    a->wide_ok ? "" : " (NOT READ)", a->narrow[0], a->narrow[1], a->narrow_ok ? "" : " (NOT READ)");
		}
	}
	say("camera: the look is over, every sensor off\n");
	thread_terminate(current_thread());
}

void
hakios_camera_look_init(void)
{
	thread_t thread;
	uint32_t which;

	if (hakios_board()->clocks.gcc == 0) {
		say("camera: the SoC file's clocks { } does not say where GCC is\n");
		return;
	}
	if (PE_parse_boot_argn("cam_sensor", &which, sizeof(which)) && which < SENSORS) {
		only = (uint8_t)which;
	}
	if (kernel_thread_start(look_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "camera-look");
		thread_deallocate(thread);
	}
}

/* The run's end, perhaps in the middle of a look: the pins and the clock (an LDO's vote ends with the restart). */
void
hakios_camera_look_quiesce(void)
{
	const struct look_sensor *s = at_work;

	leaving = true;
	if (s != NULL && camcc != 0) {
		look_down(&bus, s);
	}
}

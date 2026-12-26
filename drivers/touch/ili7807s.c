/*
 * The Ilitek ILI7807S touch screen of the Motorola Moto G60 (hanoip), on SPI, for a board that lists "touch-ili7807s".
 *
 * Which serial engine, clocks and pins is the board file's touch { }. The chip is the panel's own driver chip as well and
 * has its power with the panel, which the boot loader left on: no supply is switched here. Its firmware is sent at
 * every start (ili7807s_protocol.h), from fw/FW_ILITEK_TDDI_TM.bin of the RAM disk: the phone's own file.
 *
 * touchscreen=-1 only looks: clocks and pins as they were found, nothing configured or sent.
 * touchscreen=1 starts it.
 *
 * The chip announces a report with a short falling edge. The pin controller is told to remember that edge, without an
 * interrupt to the processor, and is asked 125 times a second.
 * The clocks and the serial engine: board/geni_spi.h, and as board/fts.c sets them up.
 *
 * NOT YET RUN ON A PHONE. Written against Motorola's kernel source and tested with a model of the chip.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/systm.h>

static vm_offset_t tlmm, gcc, se;

#define HAKIOS_MMIO_SYNC
#include "kernel.h"
#include "board.h"
#include "mmio.h"
#include "time.h"
#include "log.h"
#define printf hakios_say

extern const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);
void hakios_ili7807s_init(void);

#define FIRMWARE_NAME           "FW_ILITEK_TDDI_TM.bin"

#define HAKIOS_TLMM             tlmm
#include "tlmm.h"
#define GPIO_EDGE_CFG(n)        (GPIO_CFG(n) + 0x8)     /* bit 0 interrupt, 1 polarity, [3:2] edge, 4 remember it anyway */
#define GPIO_EDGE_SEEN(n)       (GPIO_CFG(n) + 0xc)     /* bit 0, until 0 is written */
#define EDGE_FALLING_KEPT       (1u << 4 | 2u << 2 | 1u << 1)

#define WIRED                   (&hakios_board()->touch)
#define PIN_IN                  ((unsigned)WIRED->data_in)
#define PIN_OUT                 ((unsigned)WIRED->data_out)
#define PIN_CLOCK               ((unsigned)WIRED->clock)
#define PIN_SELECT              ((unsigned)WIRED->chip_select)
#define PIN_INT                 ((unsigned)WIRED->interrupt)
#define PIN_RESET               ((unsigned)WIRED->reset)

#define GCC_SIZE                0x100000UL
#define GCC_VOTE                (gcc + WIRED->vote_register)
#define GCC_SE_CMD              (gcc + WIRED->se_clock + 0x04)
#define GCC_SE_CFG              (gcc + WIRED->se_clock + 0x08)
#define GCC_SE_DFSR             (gcc + WIRED->se_clock + 0x18)
#define GCC_SE_PERF_CFG(l)      (gcc + WIRED->se_clock + 0x20 + 4 * (l))
#define GCC_SE_PERF_M(l)        (gcc + WIRED->se_clock + 0x60 + 4 * (l))
#define GCC_SE_PERF_N(l)        (gcc + WIRED->se_clock + 0xa0 + 4 * (l))
#define XO_HZ                   19200000
#define SPI_HZ                  12000000                /* the controller's spi-max-frequency */

static uint32_t se_source_hz, se_clock_select;

#define GENI_SPI_NAME           "ili7807s"
#include "geni_spi.h"

#include "ili7807s_protocol.h"

static char sleep_event;
static void
ili_sleep_ms(uint32_t ms)
{
	assert_wait_timeout((event_t)&sleep_event, THREAD_UNINT, ms, NSEC_PER_MSEC);
	thread_block(THREAD_CONTINUE_NULL);
}

static struct ili_bus bus = { .transfer = geni_transfer, .sleep_ms = ili_sleep_ms };
static struct ili_firmware firmware;
static struct { bool down; uint32_t x, y; } contact[ILI_CONTACTS];
static uint32_t range_x, range_y;

static bool
clocks_on(void)
{
	uint32_t votes = 0;

	for (int i = 0; i < 4; i++) {
		votes |= 1u << WIRED->vote[i];          /* the wrapper's */
	}
	wr(GCC_VOTE, rd(GCC_VOTE) | votes);
	if (rd(GCC_SE_DFSR) & 1) {                      /* the engine picks one of eight rates set before */
		for (uint32_t level = 0; level < 8; level++) {
			uint32_t hz = rcg_rate(rd(GCC_SE_PERF_CFG(level)), rd(GCC_SE_PERF_M(level)), rd(GCC_SE_PERF_N(level)));

			if (hz >= SPI_HZ && (se_source_hz == 0 || hz < se_source_hz)) {
				se_source_hz = hz;
				se_clock_select = level;
			}
		}
		if (se_source_hz == 0) {
			return false;
		}
	} else {                                        /* the crystal, undivided */
		wr(GCC_SE_CFG, (rd(GCC_SE_CFG) & ~0x371fu) | 1);
		wr(GCC_SE_CMD, rd(GCC_SE_CMD) | 1);
		for (int i = 0; i < 500 && (rd(GCC_SE_CMD) & 1); i++) {
			sleep_us(10);
		}
		if (rd(GCC_SE_CMD) & 1) {
			return false;
		}
		se_source_hz = XO_HZ;
	}
	wr(GCC_VOTE, rd(GCC_VOTE) | 1u << WIRED->vote[4]);
	for (int i = 0; i < 1000; i++) {
		if (!(rd(gcc + WIRED->se_clock) & 1u << 31)) {
			return true;
		}
		sleep_us(10);
	}
	return false;
}

static void
look(const char *when)
{
	printf("ili7807s: %s: votes %#x, clocks %#x %#x %#x, rate %#x/%#x; pins in/out/clock/select %#x %#x %#x %#x, "
	    "reset %#x/%u, int %#x/%u\n", when, rd(GCC_VOTE), rd(gcc + WIRED->m_ahb_clock), rd(gcc + WIRED->s_ahb_clock),
	    rd(gcc + WIRED->se_clock), rd(GCC_SE_CFG), rd(GCC_SE_DFSR), rd(GPIO_CFG(PIN_IN)), rd(GPIO_CFG(PIN_OUT)),
	    rd(GPIO_CFG(PIN_CLOCK)), rd(GPIO_CFG(PIN_SELECT)), rd(GPIO_CFG(PIN_RESET)), rd(GPIO_IO(PIN_RESET)),
	    rd(GPIO_CFG(PIN_INT)), rd(GPIO_IO(PIN_INT)));
}

/* The chip reset, its firmware sent and running; three tries, as Motorola's driver makes. */
static bool
start(void)
{
	for (int attempt = 1; attempt <= 3; attempt++) {
		const char *problem;
		uint32_t identity;

		gpio_output(PIN_RESET, true, PULL_NONE, 2);
		ili_sleep_ms(1);
		gpio_set(PIN_RESET, false);
		ili_sleep_ms(5);
		gpio_set(PIN_RESET, true);
		ili_sleep_ms(10);
		problem = ili_start(&bus, &firmware, &identity);
		if (problem == NULL) {
			printf("ili7807s: chip %#x runs firmware %#x\n", identity, firmware.version);
			wr(GPIO_EDGE_SEEN(PIN_INT), 0);
			return true;
		}
		printf("ili7807s: try %d: %s (identity %#x)\n", attempt, problem, identity);
		if (identity >> 16 != ILI_CHIP && attempt == 3) {
			look("no answer");
		}
	}
	return false;
}

static void
post(const struct ili_frame *frame)
{
	for (uint32_t id = 0; id < ILI_CONTACTS; id++) {
		bool down = frame->active >> id & 1;

		if (!down) {
			if (contact[id].down) {
				hakios_touch_post(HAKIOS_TOUCH_UP, id, contact[id].x, contact[id].y);
			}
		} else if (!contact[id].down) {
			hakios_touch_post(HAKIOS_TOUCH_DOWN, id, frame->x[id], frame->y[id]);
		} else if (contact[id].x != frame->x[id] || contact[id].y != frame->y[id]) {
			hakios_touch_post(HAKIOS_TOUCH_MOVE, id, frame->x[id], frame->y[id]);
		}
		contact[id].down = down;
		if (down) {
			contact[id].x = frame->x[id];
			contact[id].y = frame->y[id];
		}
	}
}

static void
ili_poll_forever(void)
{
	const struct ili_frame nothing = { 0 };
	unsigned failures = 0, restarts = 0, reports = 0;

	for (;; ili_sleep_ms(8)) {
		uint8_t report[ILI_REPORT_BYTES];
		struct ili_frame frame;

		if (!(rd(GPIO_EDGE_SEEN(PIN_INT)) & 1)) {
			continue;
		}
		wr(GPIO_EDGE_SEEN(PIN_INT), 0);         /* (before the read: an edge during it is the next report's) */
		if (ili_report_read(&bus, report) && ili_report_decode(report, range_x, range_y, &frame)) {
			failures = 0;
			if (++reports == 1) {
				printf("ili7807s: the first report has arrived\n");
			}
			post(&frame);
			continue;
		}
		if (++failures <= 3) {
			printf("ili7807s: not a report: %02x %02x %02x %02x %02x\n", bus.rx[0], bus.rx[1], bus.rx[2], bus.rx[3],
			    bus.rx[4]);
		}
		if (failures >= 20) {                   /* its firmware has stopped: from the beginning */
			post(&nothing);
			failures = 0;
			if (++restarts > 3 || !start()) {
				printf("ili7807s: given up after %u reports\n", reports);
				return;
			}
		}
	}
}

static bool looking_only;

static const char *
bring_up(void)
{
	const char *problem;
	const uint8_t *file;
	uint64_t size = 0;

	/* the file first: without it nothing of the phone is changed */
	file = hakios_image_file("fw", FIRMWARE_NAME, &size, NULL);
	if (file == NULL) {
		return "fw/" FIRMWARE_NAME " is not in the RAM disk";
	}
	firmware.image = kalloc_data(ILI_IMAGE_SIZE, Z_WAITOK);
	if (firmware.image == NULL) {
		return "no memory for the firmware";
	}
	if ((problem = ili_firmware_parse(file, size, &firmware)) != NULL) {
		return problem;
	}
	range_x = firmware.by_pixel ? firmware.panel_x : ILI_REPORT_RANGE;
	range_y = firmware.by_pixel ? firmware.panel_y : ILI_REPORT_RANGE;
	printf("ili7807s: firmware %#x, core %#x, for a panel of %u x %u\n", firmware.version, firmware.core, firmware.panel_x,
	    firmware.panel_y);
	if (!clocks_on()) {
		return "the serial engine's clocks stay off";
	}
	if ((problem = geni_spi_init(SPI_HZ)) != NULL) {
		return problem;
	}
	gpio_configure(PIN_IN, 1, PULL_NONE, 6, false);
	gpio_configure(PIN_OUT, 1, PULL_NONE, 6, false);
	gpio_configure(PIN_CLOCK, 1, PULL_NONE, 6, false);
	gpio_configure(PIN_SELECT, 1, PULL_NONE, 6, false);
	gpio_configure(PIN_INT, 0, PULL_UP, 2, false);
	wr(GPIO_EDGE_CFG(PIN_INT), (rd(GPIO_EDGE_CFG(PIN_INT)) & ~0x1fu) | EDGE_FALLING_KEPT);
	return start() ? NULL : "the controller did not start";
}

static void
ili_thread(__unused void *parameter, __unused wait_result_t result)
{
	const char *problem = "the registers cannot be mapped";

	tlmm = ml_io_map(hakios_board()->pins.tlmm, TLMM_SIZE);
	gcc = ml_io_map(hakios_board()->clocks.gcc, GCC_SIZE);
	if (tlmm && gcc) {
		look("as found");
		if (looking_only) {
			thread_terminate(current_thread());
			return;
		}
		se = ml_io_map((vm_offset_t)WIRED->serial_engine, 0x4000);
		if (se) {
			problem = bring_up();
		}
	}
	if (problem == NULL) {
		printf("ili7807s: ready\n");
		ili_poll_forever();
	} else {
		printf("ili7807s: no touch screen: %s\n", problem);
	}
	if (firmware.image != NULL) {
		kfree_data(firmware.image, ILI_IMAGE_SIZE);
		firmware.image = NULL;
	}
	thread_terminate(current_thread());
}

void
hakios_ili7807s_init(void)
{
	int32_t asked = 0;
	thread_t thread;

	/* boot-arg touchscreen=1: the controller started, its touches posted to /dev/hakios-touch; -1: only looked at */
	if (!PE_parse_boot_argn("touchscreen", &asked, sizeof(asked)) || asked == 0) {
		return;
	}
	looking_only = asked == -1;
	if (hakios_board()->pins.tlmm == 0 || hakios_board()->clocks.gcc == 0 || WIRED->serial_engine == 0) {
		printf("ili7807s: the board's files do not say how it is wired (pins { }, clocks { }, touch { })\n");
		return;
	}
	if (kernel_thread_start(ili_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

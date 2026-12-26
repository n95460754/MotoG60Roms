/*
 * drivers/touch/ili7807s_protocol.h against a model of the chip: its memory, its debug interface, its checksum engine
 * and its reports. The model is made from Motorola's driver, not from a chip: what both have wrong is not found here.
 *
 *   ili7807s_test [FW_ILITEK_TDDI_TM.bin]      with a phone's own file, that one is loaded too
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/touch/ili7807s_protocol.h"

static int failed;
#define CHECK(what, ok) do { bool ok_ = (ok); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); failed += !ok_; } while (0)

/* ---- the chip ---- */
static uint8_t memory[1 << 20];
static bool ice, runs, bad_line, deaf;
static uint32_t pointer, identity, programs_started, written;
static uint8_t report[ILI_REPORT_BYTES];

static uint32_t le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static bool
chip(const uint8_t *tx, uint8_t *rx, uint32_t n)
{
	if (deaf) {
		return false;
	}
	if (tx[0] == ILI_WRITE && n == 5 && !memcmp(tx + 1, "\x25\x62\x10\x18", 4)) {
		ice = true;
		runs = false;
		for (int i = 0; i < 4; i++) memory[ILI_REG_ID + i] = (uint8_t)(identity >> 8 * i);
		return true;
	}
	if (tx[0] == ILI_WRITE && n == 5 && !memcmp(tx + 1, "\x1b\x62\x10\x18", 4)) {
		ice = false;
		return true;
	}
	if (ice && tx[0] == ILI_WRITE && tx[1] == 0x25) {
		pointer = tx[2] | tx[3] << 8 | tx[4] << 16;
		if (n > 5) {
			if (pointer < 0x40000) written += n - 5;
			memcpy(memory + pointer, tx + 5, n - 5);
			if (bad_line && pointer == 0 && n > 100) memory[77] ^= 1;
			if (pointer == 0x72100 && le(tx + 5) == 0x01000000) {
				uint32_t crc = ili_crc(memory + le(memory + 0x72104), le(memory + 0x7211c));
				for (int i = 0; i < 4; i++) memory[0x4101c + i] = (uint8_t)(crc >> 8 * i);
				memory[0x48006] = 2;
			} else if (pointer == 0x48006) {
				memory[0x48006] = 0;
			} else if (pointer == ILI_REG_CODE_RESET && tx[5] == 0xae) {
				runs = true;
				programs_started++;
			}
		}
		return true;
	}
	if (tx[0] == ILI_READ && rx) {
		memset(rx, 0, n);
		if (ice) {
			memcpy(rx + 1, memory + pointer, n - 1);
		} else if (runs) {
			rx[1] = ILI_ACK;
			memcpy(rx + 3, report, n - 3 < sizeof(report) ? n - 3 : sizeof(report));
		}
		return true;
	}
	return false;
}
static void no_wait(uint32_t ms) { (void)ms; }
static struct ili_bus bus = { .transfer = chip, .sleep_ms = no_wait };

/* ---- a firmware file made here ---- */
static char file[1 << 20];
static size_t file_size;
static uint8_t made[ILI_IMAGE_SIZE];

static void
line(uint32_t address, uint8_t type, const uint8_t *data, unsigned n)
{
	uint8_t sum = (uint8_t)(n + (address >> 8) + address + type);
	file_size += (size_t)sprintf(file + file_size, ":%02X%04X%02X", n, address & 0xffff, type);
	for (unsigned i = 0; i < n; i++) { file_size += (size_t)sprintf(file + file_size, "%02X", data[i]); sum += data[i]; }
	file_size += (size_t)sprintf(file + file_size, "%02X\n", (uint8_t)-sum);
}

static void
block(unsigned number, uint32_t start, uint32_t length)
{
	uint32_t end = start + length - 1;
	for (uint32_t i = 0; i < length; i++) made[start + i] = (uint8_t)(i * 7 + number + (i >> 8));
	if (number == 1) {
		uint8_t *info = made + end - 0x4f;
		info[0] = 0; info[16] = 0x38; info[17] = 4; info[18] = 0x9c; info[19] = 9;
	}
	uint32_t crc = ili_crc(made + start, length - 4);
	for (int i = 0; i < 4; i++) made[end - 3 + i] = (uint8_t)(crc >> (24 - 8 * i));
	line(0, 0xaf, (uint8_t[]){ start >> 16, start >> 8, start, end >> 16, end >> 8, end, number }, 7);
}

static void
make_file(void)
{
	file_size = 0;
	block(1, 0, 0x14000); block(2, 0x1d000, 0x2000); block(3, 0x1f000, 0x202);
	line(0, 0xb0, (uint8_t[]){ 2, 8, 0x70, 2 }, 4);
	line(0, 0xb0, (uint8_t[]){ 2, 6, 0x6c, 3 }, 4);
	for (uint32_t a = 0; a < 0x1f202; a += 16) {
		if ((a & 0xffff) == 0) line(0, 4, (uint8_t[]){ 0, a >> 16 }, 2);
		line(a, 0, made + a, a + 16 <= 0x1f202 ? 16 : 2);
	}
	line(0, 1, NULL, 0);
}

static void
finger(unsigned id, uint32_t x, uint32_t y)
{
	report[1 + 4 * id] = (uint8_t)((x >> 4 & 0xf0) | y >> 8);
	report[2 + 4 * id] = (uint8_t)x;
	report[3 + 4 * id] = (uint8_t)y;
	report[4 + 4 * id] = 1;
}
static void
seal(void)
{
	uint8_t sum = 0;
	for (int i = 0; i < ILI_REPORT_BYTES - 1; i++) sum += report[i];
	report[ILI_REPORT_BYTES - 1] = (uint8_t)-sum;
}

int
main(int argc, char **argv)
{
	static uint8_t image[ILI_IMAGE_SIZE];
	struct ili_firmware fw = { .image = image };
	struct ili_frame frame = { 0 };
	uint8_t got[ILI_REPORT_BYTES];
	const char *problem;
	uint32_t id;

	make_file();
	problem = ili_firmware_parse((uint8_t *)file, file_size, &fw);
	CHECK("a firmware file is read", problem == NULL && fw.panel_x == 1080 && fw.panel_y == 2460 && !fw.by_pixel);
	identity = 0x78071c00;
	CHECK("it is loaded and started", ili_start(&bus, &fw, &id) == NULL && id == identity && runs && !ice);
	CHECK("every block is where it belongs", !memcmp(memory, made, 0x14000) && !memcmp(memory + 0x20870, made + 0x1d000, 0x2000) &&
	    !memcmp(memory + 0x2066c, made + 0x1f000, 0x202));

	bad_line = true;
	programs_started = 0;
	CHECK("firmware damaged on the way is not started", ili_start(&bus, &fw, &id) != NULL && programs_started == 0);
	bad_line = false;
	identity = 0x98811700;
	written = 0;
	CHECK("nothing is written into another chip", ili_start(&bus, &fw, &id) != NULL && written == 0);
	identity = 0x78071c00;
	deaf = true;
	CHECK("a dead bus is an error", ili_start(&bus, &fw, &id) != NULL);
	deaf = false;

	char saved = file[5000];
	file[5000] = saved == '0' ? '1' : '0';
	CHECK("a damaged file is refused", ili_firmware_parse((uint8_t *)file, file_size, &fw) != NULL);
	file[5000] = saved;
	bool all = true;
	for (size_t cut = 0; cut < file_size - 12; cut += 997) all &= ili_firmware_parse((uint8_t *)file, cut, &fw) != NULL;
	CHECK("a file cut short is refused, wherever it is cut", all);
	srand(1);
	for (int i = 0; i < 300; i++) {         /* (the sanitizers look on) */
		static uint8_t junk[4096];
		memcpy(junk, file, sizeof(junk));
		for (int j = 0; j < 8; j++) junk[(unsigned)rand() % sizeof(junk)] = (uint8_t)rand();
		(void)ili_firmware_parse(junk, sizeof(junk), &fw);
	}

	CHECK("the file is read again", ili_firmware_parse((uint8_t *)file, file_size, &fw) == NULL && ili_start(&bus, &fw, &id) == NULL);
	memset(report, 0xff, sizeof(report));
	report[0] = ILI_REPORT_ID;
	finger(0, 0, 0);
	finger(3, 2047, 2047);
	finger(9, 1024, 512);
	seal();
	CHECK("a report of three fingers is read", ili_report_read(&bus, got) && ili_report_decode(got, 2048, 2048, &frame) &&
	    frame.active == (1 | 1 << 3 | 1 << 9));
	CHECK("corners and middle are where they should be", frame.x[0] == 0 && frame.y[0] == 0 && frame.x[3] == 65535 &&
	    frame.y[3] == 65535 && frame.x[9] == 32783 && frame.y[9] == 16391);
	report[6] ^= 4;
	struct ili_frame before = frame;
	CHECK("a damaged report changes nothing", ili_report_read(&bus, got) && !ili_report_decode(got, 2048, 2048, &frame) &&
	    !memcmp(&before, &frame, sizeof(frame)));
	memset(report, 0xff, sizeof(report));
	report[0] = ILI_REPORT_ID;
	seal();
	CHECK("no finger is no finger", ili_report_read(&bus, got) && ili_report_decode(got, 2048, 2048, &frame) && frame.active == 0);
	runs = false;
	CHECK("stopped firmware is noticed", !ili_report_read(&bus, got));

	if (argc > 1) {
		FILE *f = fopen(argv[1], "rb");
		size_t n = f ? fread(file, 1, sizeof(file), f) : 0;
		problem = ili_firmware_parse((uint8_t *)file, n, &fw);
		printf("     the phone's file: %s; panel %u x %u, core %#x, version %#x\n", problem ? problem : "whole", fw.panel_x,
		    fw.panel_y, fw.core, fw.version);
		CHECK("the phone's own firmware is read, for a 1080 x 2460 panel", problem == NULL && fw.panel_x == 1080 && fw.panel_y == 2460);
		memset(memory, 0, sizeof(memory));
		CHECK("... and goes into the model whole", problem == NULL && ili_start(&bus, &fw, &id) == NULL && runs);
	}
	printf("ili7807s_test: %s\n", failed ? "FAILED" : "ok");
	return failed != 0;
}

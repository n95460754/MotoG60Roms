/*
 * What is said to an Ilitek ILI7807S touch controller over SPI, apart from the wires: its frames, its debug ("ICE")
 * access to its memory, its firmware file and how that is loaded, and its touch reports.
 *
 * The chip has no flash: its firmware is sent into its memory after every reset. The file is the phone's own
 * (/vendor/firmware/FW_ILITEK_TDDI_TM.bin), and not in this repository.
 *
 * Protocol facts (commands, addresses, layouts): Motorola's kernel for this phone, android_kernel_motorola_sm6150,
 * drivers/input/touchscreen/ilitek_v3_mmi. The code here is written anew.
 *
 * The file that includes this one defines memcpy, memset and the fixed-size types first.
 */
#ifndef HAKIOS_ILI7807S_PROTOCOL_H
#define HAKIOS_ILI7807S_PROTOCOL_H

#define ILI_WRITE               0x82
#define ILI_READ                0x83
#define ILI_ACK                 0xa3            /* the second byte in, while the firmware runs */

#define ILI_CHIP                0x7807          /* [31:16] of the identity; [15:8] is 0x1c on the 7807S */
#define ILI_REG_ID              0x4009c
#define ILI_REG_CODE_RESET      0x40040

#define ILI_IMAGE_SIZE          (160 * 1024)    /* the largest address a firmware file may fill */
#define ILI_BLOCKS              17              /* block numbers are below this */
#define ILI_CHUNK               4088            /* bytes of memory written in a transfer, a multiple of 4 */
#define ILI_FRAME               (ILI_CHUNK + 8)
#define ILI_NOWHERE             0xffffffffu

enum { ILI_BLOCK_AP = 1, ILI_BLOCK_DATA = 2, ILI_BLOCK_TUNING = 3 };    /* the three normal work needs */

#define ILI_CONTACTS            10
#define ILI_REPORT_BYTES        43
#define ILI_REPORT_ID           0x5a
#define ILI_REPORT_RANGE        2048            /* coordinates are parts of this, whatever the panel */

/* How the chip is reached: a transfer with the chip selected throughout (rx may be NULL), a wait, and the buffers. */
struct ili_bus {
	bool (*transfer)(const uint8_t *tx, uint8_t *rx, uint32_t length);
	void (*sleep_ms)(uint32_t ms);
	uint8_t tx[ILI_FRAME], rx[ILI_FRAME];
};

struct ili_firmware {
	uint8_t *image;                         /* ILI_IMAGE_SIZE bytes, the caller's */
	struct { uint32_t start, length, memory; } block[ILI_BLOCKS];   /* length 0: the file has none */
	uint32_t core, version, panel_x, panel_y;
	bool by_pixel;                          /* it reports pixels, not parts of ILI_REPORT_RANGE */
};

struct ili_frame {
	uint16_t active;                        /* a bit for each finger that is down */
	uint16_t x[ILI_CONTACTS], y[ILI_CONTACTS];
};

/* CRC-32, polynomial 0x04c11db7, most significant bit first, seed all ones, not inverted at the end */
static uint32_t
ili_crc(const uint8_t *data, uint32_t length)
{
	uint32_t crc = 0xffffffff;

	for (uint32_t i = 0; i < length; i++) {
		crc ^= (uint32_t)data[i] << 24;
		for (int bit = 0; bit < 8; bit++) {
			crc = crc & 0x80000000u ? crc << 1 ^ 0x04c11db7 : crc << 1;
		}
	}
	return crc;
}

static uint32_t
ili_be(const uint8_t *data, unsigned bytes)
{
	uint32_t value = 0;

	for (unsigned i = 0; i < bytes; i++) {
		value = value << 8 | data[i];
	}
	return value;
}

/* ---- the firmware file: Intel HEX, with two kinds of line of Ilitek's own ------------------------------------- */

static int
ili_hex_digit(uint8_t c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* A block's checksum: its last four bytes, of all before them. */
static uint32_t
ili_block_crc(const struct ili_firmware *fw, unsigned n)
{
	return ili_be(fw->image + fw->block[n].start + fw->block[n].length - 4, 4);
}

/* NULL: the file is whole and has what normal work needs; otherwise what is wrong with it. */
static const char *
ili_firmware_parse(const uint8_t *file, uint64_t size, struct ili_firmware *fw)
{
	uint32_t high = 0;
	uint64_t at = 0;
	bool ended = false;

	memset(fw->image, 0xff, ILI_IMAGE_SIZE);
	memset(fw->block, 0, sizeof(fw->block));
	for (unsigned n = 0; n < ILI_BLOCKS; n++) {
		fw->block[n].memory = ILI_NOWHERE;
	}
	while (at < size && !ended) {
		uint8_t line[4 + 255 + 1], sum = 0;     /* length, address, address, type, the data, checksum */
		uint32_t bytes = 5, address;

		if (file[at] == '\r' || file[at] == '\n') {
			at++;
			continue;
		}
		if (file[at++] != ':') {
			return "a line does not start with a colon";
		}
		for (uint32_t i = 0; i < bytes; i++, at += 2) {
			int upper, lower;

			if (size - at < 2 || (upper = ili_hex_digit(file[at])) < 0 || (lower = ili_hex_digit(file[at + 1])) < 0) {
				return "a line is cut short or not hexadecimal";
			}
			line[i] = (uint8_t)(upper << 4 | lower);
			sum += line[i];
			if (i == 0) {
				bytes += line[0];
			}
		}
		if (sum != 0) {
			return "a line's checksum is wrong";
		}
		address = high + ili_be(line + 1, 2);
		switch (line[3]) {
		case 0x00:
			if (address > ILI_IMAGE_SIZE || line[0] > ILI_IMAGE_SIZE - address) {
				return "data beyond the chip's memory";
			}
			memcpy(fw->image + address, line + 4, line[0]);
			break;
		case 0x01:
			ended = true;
			break;
		case 0x02:
		case 0x04:
			if (line[0] != 2) {
				return "an address line of a wrong length";
			}
			high = line[3] == 2 ? ili_be(line + 4, 2) << 4 : ili_be(line + 4, 2) << 16;
			break;
		case 0xaf:                      /* a block: first and last address in the file, number */
			if (line[0] != 7 || line[10] >= ILI_BLOCKS || ili_be(line + 7, 3) >= ILI_IMAGE_SIZE ||
			    ili_be(line + 7, 3) < ili_be(line + 4, 3) + 4) {
				return "a block that cannot be";
			}
			fw->block[line[10]].start = ili_be(line + 4, 3);
			fw->block[line[10]].length = ili_be(line + 7, 3) - ili_be(line + 4, 3) + 1;
			break;
		case 0xb0:                      /* where in the chip's memory a block goes */
			if (line[0] != 4 || line[7] >= ILI_BLOCKS) {
				return "a block's place that cannot be";
			}
			fw->block[line[7]].memory = ili_be(line + 4, 3);
			break;
		default:                        /* (a start address: of no use here) */
			break;
		}
	}
	if (!ended) {
		return "the file has no end line";
	}
	for (unsigned n = 0; n < ILI_BLOCKS; n++) {
		if (fw->block[n].length != 0 &&
		    ili_crc(fw->image + fw->block[n].start, fw->block[n].length - 4) != ili_block_crc(fw, n)) {
			return "a block's checksum is wrong";
		}
	}
	if (fw->block[ILI_BLOCK_AP].length < 0x50 || fw->block[ILI_BLOCK_DATA].length == 0 ||
	    fw->block[ILI_BLOCK_TUNING].length == 0) {
		return "a block that normal work needs is missing";
	}
	if (fw->block[ILI_BLOCK_AP].memory == ILI_NOWHERE) {
		fw->block[ILI_BLOCK_AP].memory = 0;
	}
	if (fw->block[ILI_BLOCK_DATA].memory == ILI_NOWHERE || fw->block[ILI_BLOCK_TUNING].memory == ILI_NOWHERE) {
		return "it does not say where its data goes";
	}
	/* what the program block says of itself, 0x4f bytes before its last one */
	const uint8_t *info = fw->image + fw->block[ILI_BLOCK_AP].start + fw->block[ILI_BLOCK_AP].length - 1 - 0x4f;

	fw->by_pixel = info[0] & 1;
	fw->panel_x = info[16] | (uint32_t)info[17] << 8;
	fw->panel_y = info[18] | (uint32_t)info[19] << 8;
	fw->version = ili_be(info + 48, 4);
	fw->core = ili_be(info + 68, 4);
	return NULL;
}

/* ---- the chip's memory, by its debug interface ("ICE"), its processor stopped --------------------------------- */

static bool
ili_command(struct ili_bus *bus, uint32_t command, const uint8_t *data, uint32_t length)
{
	bus->tx[0] = ILI_WRITE;
	for (int i = 0; i < 4; i++) {
		bus->tx[1 + i] = (uint8_t)(command >> 8 * i);
	}
	memcpy(bus->tx + 5, data, length);
	return bus->transfer(bus->tx, NULL, 5 + length);
}

#define ILI_AT(address)         (0x25u | (uint32_t)(address) << 8)

static bool
ili_ice(struct ili_bus *bus, bool on)
{
	return ili_command(bus, on ? 0x18106225 : 0x1810621b, (const uint8_t *)"", 0);
}

static bool
ili_memory_write(struct ili_bus *bus, uint32_t address, uint32_t value, uint32_t bytes)
{
	uint8_t data[4];

	for (int i = 0; i < 4; i++) {
		data[i] = (uint8_t)(value >> 8 * i);
	}
	return ili_command(bus, ILI_AT(address), data, bytes);
}

static bool
ili_memory_read(struct ili_bus *bus, uint32_t address, uint8_t *data, uint32_t bytes)
{
	if (bytes + 1 > ILI_FRAME || !ili_command(bus, ILI_AT(address), (const uint8_t *)"", 0)) {
		return false;
	}
	memset(bus->tx, 0, bytes + 1);
	bus->tx[0] = ILI_READ;
	if (!bus->transfer(bus->tx, bus->rx, bytes + 1)) {
		return false;
	}
	memcpy(data, bus->rx + 1, bytes);
	return true;
}

static bool
ili_register(struct ili_bus *bus, uint32_t address, uint32_t *value)
{
	uint8_t data[4];

	if (!ili_memory_read(bus, address, data, 4)) {
		return false;
	}
	*value = data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
	return true;
}

/* The checksum of a piece of its memory, which the chip works out itself with its DMA engine. */
static bool
ili_memory_crc(struct ili_bus *bus, uint32_t address, uint32_t length, uint32_t *crc)
{
	const struct { uint32_t at, value, bytes; } steps[] = {
		{ 0x72104, address, 4 }, { 0x72108, 0x80000001, 4 },            /* from */
		{ 0x72114, 0x0002725c, 4 }, { 0x72118, 0x80000000, 4 },         /* to */
		{ 0x7211c, length, 4 },
		{ 0x41016, 0, 1 }, { 0x41017, 3, 1 }, { 0x41016, 1, 1 },        /* the checksum: off, of the DMA, on */
		{ 0x72100, 0x02000000, 4 }, { 0x48006, 2, 1 }, { 0x72100, 0x01000000, 4 },      /* stop, forget, start */
	};

	for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
		if (!ili_memory_write(bus, steps[i].at, steps[i].value, steps[i].bytes)) {
			return false;
		}
	}
	for (int i = 0; i < 50; i++) {
		uint8_t done = 0;

		bus->sleep_ms(1);
		if (!ili_memory_read(bus, 0x48006, &done, 1)) {
			return false;
		}
		if (done & 2) {
			return ili_register(bus, 0x4101c, crc);
		}
	}
	return false;
}

/*
 * The firmware into the chip, just reset, and started. NULL: it runs; otherwise what went wrong. *identity is what
 * the chip said it is; nothing is written into one that is not an ILI7807.
 */
static const char *
ili_start(struct ili_bus *bus, const struct ili_firmware *fw, uint32_t *identity)
{
	static const uint8_t needed[] = { ILI_BLOCK_AP, ILI_BLOCK_DATA, ILI_BLOCK_TUNING };

	*identity = 0;
	if (!ili_ice(bus, true) || !ili_register(bus, ILI_REG_ID, identity)) {
		return "the bus failed";
	}
	if (*identity >> 16 != ILI_CHIP) {
		return "no ILI7807 answers";
	}
	for (unsigned i = 0; i < sizeof(needed); i++) {
		const uint32_t start = fw->block[needed[i]].start, length = fw->block[needed[i]].length;
		const uint32_t memory = fw->block[needed[i]].memory, wanted = ili_block_crc(fw, needed[i]);
		uint32_t found = 0;
		uint8_t tail[4];

		for (uint32_t done = 0; done < length; done += ILI_CHUNK) {
			uint32_t bytes = length - done < ILI_CHUNK ? length - done : ILI_CHUNK;

			if (bytes & 3) {                /* (memory is written in whole words) */
				uint8_t last[4] = { 0xff, 0xff, 0xff, 0xff };

				memcpy(last, fw->image + start + done + (bytes & ~3u), bytes & 3);
				if ((bytes & ~3u) != 0 &&
				    !ili_command(bus, ILI_AT(memory + done), fw->image + start + done, bytes & ~3u)) {
					return "the bus failed while the firmware was sent";
				}
				if (!ili_command(bus, ILI_AT(memory + done + (bytes & ~3u)), last, 4)) {
					return "the bus failed while the firmware was sent";
				}
			} else if (!ili_command(bus, ILI_AT(memory + done), fw->image + start + done, bytes)) {
				return "the bus failed while the firmware was sent";
			}
		}
		if (!ili_memory_crc(bus, memory, length - 4, &found) || !ili_memory_read(bus, memory + length - 4, tail, 4)) {
			return "the chip does not work out a checksum";
		}
		if (found != wanted || ili_be(tail, 4) != wanted) {
			return "the firmware did not arrive whole";
		}
	}
	if (!ili_memory_write(bus, ILI_REG_CODE_RESET, 0xae, 1) || !ili_ice(bus, false)) {
		return "the bus failed when the firmware was to start";
	}
	bus->sleep_ms(12);
	return NULL;
}

/* ---- touches ----------------------------------------------------------------------------------------------- */

/* The report the chip has announced with its interrupt line; false: the firmware does not answer. */
static bool
ili_report_read(struct ili_bus *bus, uint8_t report[ILI_REPORT_BYTES])
{
	memset(bus->tx, 0, 3 + ILI_REPORT_BYTES);
	bus->tx[0] = ILI_READ;
	if (!bus->transfer(bus->tx, bus->rx, 3 + ILI_REPORT_BYTES) || bus->rx[1] != ILI_ACK) {
		return false;
	}
	memcpy(report, bus->rx + 3, ILI_REPORT_BYTES);
	return true;
}

/*
 * A report's fingers, 0 to 65535 across the panel; false: it is not a report of touches, or a damaged one, and *frame
 * is left alone. range_x and range_y are how many positions there are each way.
 */
static bool
ili_report_decode(const uint8_t *report, uint32_t range_x, uint32_t range_y, struct ili_frame *frame)
{
	struct ili_frame result = { 0 };
	uint8_t sum = 0;

	for (unsigned i = 0; i < ILI_REPORT_BYTES; i++) {
		sum += report[i];               /* (the last byte makes the sum 0) */
	}
	if (report[0] != ILI_REPORT_ID || sum != 0 || range_x < 2 || range_y < 2) {
		return false;
	}
	for (unsigned id = 0; id < ILI_CONTACTS; id++) {
		const uint8_t *at = report + 1 + 4 * id;
		uint32_t x = (uint32_t)(at[0] & 0xf0) << 4 | at[1], y = (uint32_t)(at[0] & 0x0f) << 8 | at[2];

		if ((at[0] == 0xff && at[1] == 0xff && at[2] == 0xff) || x >= range_x || y >= range_y) {
			continue;               /* no such finger, or not on the panel */
		}
		result.active |= (uint16_t)(1u << id);
		result.x[id] = (uint16_t)(x * 65535 / (range_x - 1));
		result.y[id] = (uint16_t)(y * 65535 / (range_y - 1));
	}
	*frame = result;
	return true;
}

#endif /* HAKIOS_ILI7807S_PROTOCOL_H */

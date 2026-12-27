// SPDX-License-Identifier: GPL-2.0
/*
 * Starts a boot image for the Moto G60 (stage0.img, stage2.img: header v3, U-Boot as the kernel) from a running Android,
 * by kexec. Memory only: nothing is written to the phone's storage. Needs root, and either a kernel with CONFIG_KEXEC or
 * hakios_kexec-*.ko (module/) in the current directory, one of them made for the kernel that runs.
 *
 *   hakios-start check IMAGE    can this phone do it, and where would everything go; changes nothing
 *   hakios-start load IMAGE     the same, and hand it to the kernel; Android runs on
 *   hakios-start unload         take it back
 *   hakios-start go IMAGE       load, stop Android's screen, show an empty picture for U-Boot, jump
 *   -n (first)                  not a Moto G60 (QEMU): no check of the model, no screen
 *
 * What U-Boot gets is what the phone's boot loader gives it: x0 = the device tree this phone's boot loader made (with the
 * addresses of the ramdisk exchanged), x1..x3 = 0, MMU off.
 */
#define _GNU_SOURCE
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include "module/hakios_kexec.h"

#define PAGE		4096UL
#define UP(x, a)	(((x) + (a) - 1) & ~((uint64_t)(a) - 1))
#define KEXEC_ARM64	(183UL << 16)
#define WIDTH		1080
#define HEIGHT		2460

struct buf { uint8_t *p; size_t n; };
struct range { uint64_t lo, hi; };
struct segment { const void *buf; size_t bufsz; uint64_t mem; size_t memsz; };

static __attribute__((noreturn, format(printf, 1, 2))) void die(const char *f, ...)
{
	va_list a;

	va_start(a, f);
	printf("NO: ");
	vprintf(f, a);
	printf("\n");
	va_end(a);
	exit(1);
}

static int slurp(const char *name, struct buf *b, size_t max)
{
	int fd = open(name, O_RDONLY | O_CLOEXEC);
	size_t room = 1 << 20;
	ssize_t r = 0;

	b->n = 0;
	if (fd < 0)
		return -1;
	b->p = malloc(room);
	while (b->p && b->n < max && (r = read(fd, b->p + b->n, room - b->n)) > 0) {
		b->n += r;
		if (b->n == room)
			b->p = realloc(b->p, room *= 2);
	}
	close(fd);
	return b->p && !r ? 0 : -1;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

/* RFC 1951 and 1952 */
struct bits { const uint8_t *p, *end; uint32_t hold; int have, bad; };
struct code { uint16_t count[16], symbol[288]; };

static uint32_t take(struct bits *b, int n)
{
	uint32_t v;

	while (b->have < n) {
		if (b->p == b->end) {
			b->bad = 1;
			return 0;
		}
		b->hold |= (uint32_t)*b->p++ << b->have;
		b->have += 8;
	}
	v = b->hold & ((1u << n) - 1);
	b->hold >>= n;
	b->have -= n;
	return v;
}

static void build(struct code *c, const uint8_t *len, int n)
{
	uint16_t at[16] = { 0 };

	memset(c, 0, sizeof(*c));
	for (int i = 0; i < n; i++)
		c->count[len[i]]++;
	c->count[0] = 0;
	for (int i = 1; i < 15; i++)
		at[i + 1] = at[i] + c->count[i];
	for (int i = 0; i < n; i++)
		if (len[i])
			c->symbol[at[len[i]]++] = i;
}

static int decode(struct bits *b, const struct code *c)
{
	int code = 0, first = 0, index = 0;

	for (int n = 1; n < 16 && !b->bad; n++) {
		code |= take(b, 1);
		if (code - first < c->count[n])
			return c->symbol[index + code - first];
		index += c->count[n];
		first = (first + c->count[n]) << 1;
		code <<= 1;
	}
	b->bad = 1;
	return -1;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = ~0u;

	while (n--) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
	}
	return ~c;
}

static int gunzip(const uint8_t *in, size_t n, struct buf *out)
{
	static const uint16_t lbase[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99,
		115, 131, 163, 195, 227, 258 };
	static const uint8_t lext[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
	static const uint16_t dbase[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025,
		1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
	static const uint8_t order[] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	struct bits b = { .p = in + 10, .end = in + n };
	size_t at = 0;
	int last;

	/* mkbootimg_v3.py writes no optional fields */
	if (n < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8 || in[3])
		return -1;
	out->n = le32(in + n - 4);
	if (out->n > 64 << 20 || !(out->p = malloc(out->n + 1)))
		return -1;
	do {
		struct code lit, dist;
		uint8_t len[320] = { 0 };
		int type, nl = 288, nd = 30;

		last = take(&b, 1);
		type = take(&b, 2);
		if (!type) {
			size_t want;

			b.hold = b.have = 0;
			if (b.end - b.p < 4)
				return -1;
			want = b.p[0] | b.p[1] << 8;
			if ((want ^ (b.p[2] | b.p[3] << 8)) != 0xffff || want > (size_t)(b.end - b.p - 4) || want > out->n - at)
				return -1;
			memcpy(out->p + at, b.p + 4, want);
			b.p += 4 + want;
			at += want;
			continue;
		}
		if (type == 3)
			return -1;
		if (type == 1) {
			memset(len, 8, 144);
			memset(len + 144, 9, 112);
			memset(len + 256, 7, 24);
			memset(len + 280, 8, 8);
			memset(len + 288, 5, 30);
		} else {
			uint8_t small[19] = { 0 };
			int nc, i = 0;

			nl = take(&b, 5) + 257;
			nd = take(&b, 5) + 1;
			nc = take(&b, 4) + 4;
			while (i < nc)
				small[order[i++]] = take(&b, 3);
			build(&lit, small, 19);
			for (i = 0; i < nl + nd;) {
				int s = decode(&b, &lit), v = 0, times = 1;

				if (b.bad)
					return -1;
				if (s < 16)
					v = s;
				else if (s == 16) {
					if (!i)
						return -1;
					v = len[i - 1];
					times = 3 + take(&b, 2);
				} else
					times = s == 17 ? 3 + take(&b, 3) : 11 + take(&b, 7);
				if (i + times > nl + nd)
					return -1;
				while (times--)
					len[i++] = v;
			}
		}
		if (nl > 288)
			return -1;
		build(&lit, len, nl);
		build(&dist, len + nl, nd);
		for (;;) {
			int s = decode(&b, &lit), d;
			size_t many, back;

			if (b.bad)
				return -1;
			if (s < 256) {
				if (at == out->n)
					return -1;
				out->p[at++] = s;
				continue;
			}
			if (s == 256)
				break;
			if (s > 285)
				return -1;
			many = lbase[s - 257] + take(&b, lext[s - 257]);
			d = decode(&b, &dist);
			if (b.bad || d > 29)
				return -1;
			back = dbase[d] + take(&b, d < 4 ? 0 : d / 2 - 1);
			if (b.bad || back > at || many > out->n - at)
				return -1;
			for (; many--; at++)
				out->p[at] = out->p[at - back];
		}
	} while (!last && !b.bad);
	return b.bad || at != out->n || crc32(out->p, at) != le32(in + n - 8) ? -1 : 0;
}

/* The device tree: finds a property by path; for every node NODE/x with a "reg" (two cells each) calls back */
struct fdt { uint8_t *p; uint32_t n, st, str; };

static int fdt_open(struct fdt *f, struct buf *b)
{
	f->p = b->p;
	if (b->n < 40 || be32(b->p) != 0xd00dfeed)
		return -1;
	f->n = be32(b->p + 4);
	f->st = be32(b->p + 8);
	f->str = be32(b->p + 12);
	return f->n > b->n || f->st >= f->n || f->str >= f->n || f->st & 3 ? -1 : 0;
}

/* each(): the path of the node, the property, its value */
static int fdt_walk(struct fdt *f, void (*each)(void *, const char *, const char *, uint8_t *, uint32_t), void *arg)
{
	char path[1024] = "";
	uint32_t at = f->st;
	int depth = 0;

	while (at + 4 <= f->n) {
		uint32_t t = be32(f->p + at);

		at += 4;
		if (t == 1) {
			size_t len = strnlen((char *)f->p + at, f->n - at), have = strlen(path);

			if (at + len >= f->n || have + len + 2 > sizeof(path))
				return -1;
			if (depth++)
				sprintf(path + have, "/%s", f->p + at);
			at = UP(at + len + 1, 4);
		} else if (t == 2) {
			char *s = strrchr(path, '/');

			if (s)
				*s = 0;
			if (--depth < 0)
				return -1;
		} else if (t == 3) {
			uint32_t len, name;

			if (at + 8 > f->n)
				return -1;
			len = be32(f->p + at);
			name = be32(f->p + at + 4);
			if (len > f->n - at - 8 || name >= f->n - f->str)
				return -1;
			each(arg, path, (char *)f->p + f->str + name, f->p + at + 8, len);
			at = UP(at + 8 + len, 4);
		} else if (t == 9) {
			return 0;
		} else if (t != 4) {
			return -1;
		}
	}
	return -1;
}

struct plan {
	int hanoip, initrds, ncells_bad;
	uint64_t initrd_lo, initrd_hi;		/* to write */
	struct range taken[128];
	int ntaken;
};

static void avoid(struct plan *p, uint64_t lo, uint64_t size)
{
	if (!size)
		return;
	if (p->ntaken == 128)
		die("too many reserved regions");
	p->taken[p->ntaken++] = (struct range){ lo, lo + size };
}

static void look(void *arg, const char *path, const char *name, uint8_t *v, uint32_t len)
{
	struct plan *p = arg;

	if (!*path && !strcmp(name, "compatible") && memmem(v, len, "qcom,sdmmagpie", 14))
		p->hanoip |= 1;
	if (!*path && !strcmp(name, "model") && memmem(v, len, "hanoip", 6))
		p->hanoip |= 2;
	if (!strcmp(path, "/reserved-memory") && !strcmp(name, "#size-cells") && be32(v) != 2)
		p->ncells_bad = 1;
	if (!strncmp(path, "/reserved-memory/", 17) && !strcmp(name, "reg"))
		for (; len >= 16; v += 16, len -= 16)
			avoid(p, (uint64_t)be32(v) << 32 | be32(v + 4), (uint64_t)be32(v + 8) << 32 | be32(v + 12));
	if (!strcmp(path, "/chosen") && (!strcmp(name, "linux,initrd-start") || !strcmp(name, "linux,initrd-end"))) {
		uint64_t to = name[13] == 's' ? p->initrd_lo : p->initrd_hi;

		p->initrds++;
		for (uint32_t i = len; i--; to >>= 8)
			v[i] = to;
	}
}

static void iomem(struct range *ram, uint64_t *kernel)
{
	FILE *f = fopen("/proc/iomem", "re");
	struct range now = { 0, 0 };
	char line[256];

	if (!f)
		die("/proc/iomem: %s", strerror(errno));
	*kernel = 0;
	while (fgets(line, sizeof(line), f)) {
		unsigned long lo, hi;

		if (sscanf(line, " %lx-%lx", &lo, &hi) != 2)
			continue;
		if (strstr(line, ": System RAM"))
			now = (struct range){ lo, hi + 1 };
		else if (strstr(line, ": Kernel code") && lo >= now.lo && hi < now.hi) {
			*ram = now;
			*kernel = lo;
		}
	}
	fclose(f);
	if (!*kernel)
		die("where the running kernel is cannot be read (is this root?)");
}

/*
 * Everything goes where the running kernel is and on from there: ordinary memory, lent to no other processor, and U-Boot
 * comes to lie where the phone's boot loader puts it.
 */
static struct segment seg[4];
static uint64_t start;

static void prepare(const char *image, int any)
{
	static uint32_t jump[PAGE / 4] = {
		0x580000c0,	/* ldr x0, 1f */
		0xd2800001,	/* mov x1, #0 */
		0xd2800002,	/* mov x2, #0 */
		0xd2800003,	/* mov x3, #0 */
		0x58000084,	/* ldr x4, 2f */
		0xd61f0080,	/* br x4 */
				/* 1: the device tree; 2: U-Boot */
	};
	struct buf img, uboot, tree, more = { 0 };
	struct plan p = { 0 };
	struct range ram;
	uint32_t kn, rn;
	uint64_t kernel, at, big;
	struct fdt f;

	if (slurp(image, &img, 512 << 20))
		die("%s: %s", image, strerror(errno));
	if (img.n < PAGE || memcmp(img.p, "ANDROID!", 8) || le32(img.p + 40) != 3)
		die("%s is no boot image with header version 3", image);
	kn = le32(img.p + 8);
	rn = le32(img.p + 12);
	if (kn > img.n - PAGE || UP(kn, PAGE) > img.n - PAGE || rn > img.n - PAGE - UP(kn, PAGE))
		die("%s is cut off", image);
	if (gunzip(img.p + PAGE, kn, &uboot))
		die("U-Boot in %s is damaged", image);
	if (uboot.n < 64 || memcmp(uboot.p + 56, "ARMd", 4))
		die("what %s starts is no arm64 image", image);
	/* Android has a kernel that is much bigger: this is not for starting another Android */
	if (!memmem(uboot.p, uboot.n, "U-Boot", 6))
		die("%s has no U-Boot in it", image);
	more.p = img.p + PAGE + UP(kn, PAGE);
	more.n = rn;

	if (slurp("/sys/firmware/fdt", &tree, 16 << 20) || fdt_open(&f, &tree))
		die("the boot loader's device tree cannot be read (is this root?)");
	iomem(&ram, &kernel);

	big = le64(uboot.p + 16) > uboot.n ? le64(uboot.p + 16) : uboot.n;
	at = kernel;
	if ((at & 0x1fffff) != (le64(uboot.p + 8) & 0x1fffff) && !any)
		die("the kernel is not where the boot loader puts one: %#lx", (unsigned long)at);
	if (any)
		at = (at & ~0x1fffffUL) + le64(uboot.p + 8);
	seg[0] = (struct segment){ uboot.p, uboot.n, at, UP(big, PAGE) };
	at = UP(at + seg[0].memsz, 1 << 21);
	/* U-Boot may make it bigger: room behind it */
	seg[1] = (struct segment){ tree.p, f.n, at, UP(f.n + 65536, PAGE) };
	at += seg[1].memsz;
	seg[2] = (struct segment){ jump, sizeof(jump), at, PAGE };
	start = at;
	at = UP(at + PAGE, 1 << 21);
	seg[3] = (struct segment){ more.p, more.n, at, UP(more.n, PAGE) };
	*(uint64_t *)(void *)(jump + 6) = seg[1].mem;
	*(uint64_t *)(void *)(jump + 8) = seg[0].mem;

	p.initrd_lo = seg[3].mem;
	p.initrd_hi = seg[3].mem + more.n;
	if (fdt_walk(&f, look, &p) || p.ncells_bad)
		die("the boot loader's device tree makes no sense");
	if (!any && p.hanoip != 3)
		die("this is not a Moto G60 (hanoip)");
	if (p.initrds != 2)
		die("the boot loader's device tree has no ramdisk to exchange");
	for (int i = 0; i < 4; i++) {
		uint64_t lo = seg[i].mem, hi = lo + seg[i].memsz;

		if (lo < ram.lo || hi > ram.hi)
			die("%s does not fit into this piece of memory", image);
		for (int j = 0; j < p.ntaken; j++)
			if (lo < p.taken[j].hi && hi > p.taken[j].lo)
				die("%s does not fit in front of the reserved memory at %#lx", image, (unsigned long)p.taken[j].lo);
	}
	printf("U-Boot %#lx, device tree %#lx, jump %#lx, ramdisk %#lx (%zu bytes)\n", (unsigned long)seg[0].mem,
	       (unsigned long)seg[1].mem, (unsigned long)start, (unsigned long)seg[3].mem, more.n);
}

#define DOOR	"/proc/hakios_kexec"

static const char *module;	/* the one for this kernel */
static int door = -1;		/* the module's, if it is what does it */

static int has_kexec(void)
{
	return !access("/sys/kernel/kexec_loaded", F_OK);
}

static void can_kexec(void)
{
	struct buf ko, off;
	struct utsname u;
	glob_t all;

	if (has_kexec() || !access(DOOR, F_OK))
		return;
	if (glob("hakios_kexec-*.ko", 0, NULL, &all) || uname(&u))
		die("this kernel has no kexec");
	/* the module checks it again */
	for (size_t i = 0; i < all.gl_pathc && !module; i++)
		if (!slurp(all.gl_pathv[i], &ko, 16 << 20) && memmem(ko.p, ko.n, u.version, strlen(u.version) + 1) &&
		    memmem(ko.p, ko.n, u.release, strlen(u.release)))
			module = all.gl_pathv[i];
	if (!module)
		die("this kernel has no kexec, and the module is for another one: %s %s", u.release, u.version);
	if (!slurp("/proc/sys/kernel/modules_disabled", &off, PAGE) && off.n && off.p[0] != '0')
		die("this kernel has no kexec, and takes no modules any more");
}

static void open_door(void)
{
	int fd;

	if (has_kexec())
		return;
	if (access(DOOR, F_OK)) {
		fd = open(module, O_RDONLY | O_CLOEXEC);
		if (fd < 0 || syscall(SYS_finit_module, fd, "", 0))
			die("the kernel does not take the module: %s", strerror(errno));
		close(fd);
	}
	door = open(DOOR, O_RDWR | O_CLOEXEC);
	if (door < 0)
		die(DOOR ": %s", strerror(errno));
}

static int unload(void)
{
	return door >= 0 ? ioctl(door, HAKIOS_UNLOAD) : (int)syscall(SYS_kexec_load, 0UL, 0UL, NULL, KEXEC_ARM64);
}

static void load(void)
{
	struct hakios_load h = { .start = start, .segments = seg[3].bufsz ? 4 : 3 };

	open_door();
	if (door >= 0) {
		for (uint32_t i = 0; i < h.segments; i++)
			h.seg[i] = (struct hakios_segment){ (uintptr_t)seg[i].buf, seg[i].bufsz, seg[i].mem, seg[i].memsz };
		if (ioctl(door, HAKIOS_LOAD, &h))
			die("the module does not take it: %s", strerror(errno));
		return;
	}
	if (syscall(SYS_kexec_load, start, seg[3].bufsz ? 4UL : 3UL, seg, KEXEC_ARM64))
		die("the kernel does not take it: %s", strerror(errno));
}

/* One picture of the shape U-Boot expects, on the phone's own screen */
/*
 * Android leaves its own wishes for the display's clock and memory speed behind, made for its last picture. Too little, and
 * the screen shows stripes. These are the driver's own defaults, its highest: qcom,sde-max-bw-high-kbps and clock-max-rate.
 */
static void full_speed(int fd, uint32_t crtc)
{
	static const struct { const char *name; uint64_t want; } speeds[] = {
		{ "core_clk", 430000000 }, { "core_ab", 7100000000 }, { "core_ib", 7100000000 }, { "llcc_ab", 7100000000 },
		{ "llcc_ib", 7100000000 }, { "dram_ab", 7100000000 }, { "dram_ib", 7100000000 },
	};
	uint32_t ids[128];
	uint64_t values[128];
	struct drm_mode_obj_get_properties all = { .props_ptr = (uintptr_t)ids, .prop_values_ptr = (uintptr_t)values,
		.count_props = 128, .obj_id = crtc, .obj_type = DRM_MODE_OBJECT_CRTC };

	if (ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &all) || all.count_props > 128) {
		printf("the display's speed is not known\n");
		return;
	}
	for (uint32_t i = 0; i < all.count_props; i++) {
		struct drm_mode_get_property p = { .prop_id = ids[i] };

		if (ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p))
			continue;
		for (size_t k = 0; k < sizeof(speeds) / sizeof(*speeds); k++) {
			struct drm_mode_obj_set_property set = { .value = speeds[k].want, .prop_id = ids[i], .obj_id = crtc,
				.obj_type = DRM_MODE_OBJECT_CRTC };

			if (!strcmp(p.name, speeds[k].name))
				printf("%s was %llu%s\n", p.name, (unsigned long long)values[i],
				       ioctl(fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &set) ? ", stays" : "");
		}
	}
}

static const char *screen(void)
{
	struct drm_mode_card_res res = { 0 };
	struct drm_mode_create_dumb dumb = { .width = 1088, .height = HEIGHT, .bpp = 32 };
	struct drm_mode_fb_cmd2 fb = { .width = WIDTH, .height = HEIGHT, .pixel_format = DRM_FORMAT_XRGB8888 };
	struct drm_mode_map_dumb map = { 0 };
	uint32_t crtcs[16], cons[16];
	uint32_t *pix;
	int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);

	if (fd < 0)
		return "no /dev/dri/card0";
	for (int i = 0; ioctl(fd, DRM_IOCTL_SET_MASTER, 0); i++) {
		if (i == 50)
			return "Android does not let go of the screen";
		usleep(100000);
	}
	res.crtc_id_ptr = (uintptr_t)crtcs;
	res.connector_id_ptr = (uintptr_t)cons;
	res.count_crtcs = res.count_connectors = 16;
	if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) || res.count_crtcs > 16 || res.count_connectors > 16)
		return "the screens cannot be listed";
	if (ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb))
		return "no memory for a picture";
	map.handle = fb.handles[0] = dumb.handle;
	fb.pitches[0] = WIDTH * 4;
	if (ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fb) || ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map))
		return "the picture is not accepted";
	pix = mmap(NULL, dumb.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, map.offset);
	if (pix == MAP_FAILED)
		return "the picture cannot be drawn";
	for (int i = 0; i < WIDTH * HEIGHT; i++)
		pix[i] = i / WIDTH < 24 ? 0xffffff : 0;
	for (uint32_t i = 0; i < res.count_connectors; i++) {
		struct drm_mode_get_connector c = { .connector_id = cons[i] };
		struct drm_mode_modeinfo modes[32];
		uint32_t encs[8];

		if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) || c.connector_type != DRM_MODE_CONNECTOR_DSI ||
		    c.connection != 1 || c.count_modes > 32 || c.count_encoders > 8)
			continue;
		c.modes_ptr = (uintptr_t)modes;
		c.encoders_ptr = (uintptr_t)encs;
		c.count_props = 0;
		if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c))
			continue;
		for (uint32_t e = 0; e < c.count_encoders; e++) {
			struct drm_mode_get_encoder enc = { .encoder_id = encs[e] };

			if (ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc))
				continue;
			for (uint32_t m = 0; m < c.count_modes; m++)
				for (uint32_t k = 0; k < res.count_crtcs; k++) {
					struct drm_mode_crtc set = { .set_connectors_ptr = (uintptr_t)&cons[i], .count_connectors = 1,
						.crtc_id = crtcs[k], .fb_id = fb.fb_id, .mode_valid = 1, .mode = modes[m] };

					if (modes[m].hdisplay != WIDTH || modes[m].vdisplay != HEIGHT || !(enc.possible_crtcs >> k & 1))
						continue;
					if (!ioctl(fd, DRM_IOCTL_MODE_SETCRTC, &set)) {
						full_speed(fd, crtcs[k]);
						return NULL;	/* fd stays open: closing it switches the screen off */
					}
				}
		}
	}
	return "the screen does not take the picture";
}

static void run(const char *cmd)
{
	if (system(cmd))
		printf("(%s: did not work)\n", cmd);
}

static void put(const char *name, const char *text)
{
	int fd = open(name, O_WRONLY | O_CLOEXEC);

	if (fd < 0 || write(fd, text, strlen(text)) < 0)
		printf("(%s: %s)\n", name, strerror(errno));
	if (fd >= 0)
		close(fd);
}

#define HWC "vendor.hwcomposer-2-4"

int main(int argc, char **argv)
{
	int any = argc > 1 && !strcmp(argv[1], "-n");
	const char *what, *image, *bad;

	setvbuf(stdout, NULL, _IOLBF, 0);
	argc -= any;
	argv += any;
	what = argc > 1 ? argv[1] : "";
	image = argc > 2 ? argv[2] : NULL;
	if (!strcmp(what, "unload")) {
		if (!has_kexec() && access(DOOR, F_OK))
			die("nothing is loaded");
		open_door();
		if (unload())
			die("%s", strerror(errno));
		printf("OK: unloaded\n");
		return 0;
	}
	if (!image || (strcmp(what, "check") && strcmp(what, "load") && strcmp(what, "go")))
		die("hakios-start [-n] check|load|go IMAGE, or unload");
	if (geteuid())
		die("not root");
	can_kexec();
	prepare(image, any);
	if (!strcmp(what, "check")) {
		printf("OK: ready\n");
		return 0;
	}
	load();
	printf("OK: loaded\n");
	if (!strcmp(what, "load"))
		return 0;

	if (!any) {
		/* Android's screen goes, and with it the app that called: on alone */
		signal(SIGHUP, SIG_IGN);
		signal(SIGPIPE, SIG_IGN);
		signal(SIGTERM, SIG_IGN);
		if (fork())
			return 0;
		setsid();
		printf("Android ends\n");
		sync();		/* or the log is lost with it */
		run("/system/bin/stop");
		run("/system/bin/setprop ctl.stop " HWC);
		/* or it goes on writing what it receives into memory that is no longer Android's */
		run("/system/bin/ip link set wlan0 down");
		bad = screen();
		if (bad) {
			printf("NO: %s; Android goes on\n", bad);
			unload();
			run("/system/bin/setprop ctl.start " HWC);
			run("/system/bin/start");
			return 1;
		}
		printf("the picture is on the screen\n");
		put("/sys/class/backlight/panel0-backlight/brightness", "1024");
	}
	sync();
	sleep(1);
	sync();
	if (door >= 0)
		ioctl(door, HAKIOS_JUMP, any ? 0UL : 1UL);
	else
		syscall(SYS_reboot, 0xfee1dead, 672274793, 0x45584543, NULL);
	/* still here: a restart is the way back to a whole Android */
	printf("NO: the jump failed: %s\n", strerror(errno));
	if (!any)
		run("/system/bin/reboot");
	return 1;
}

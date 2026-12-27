// SPDX-License-Identifier: GPL-2.0
/*
 * kexec for a kernel that was built without it: PixelOS's for the Moto G60. Loaded into the running Android, it changes
 * nothing until it is asked to jump, and is gone after a restart. The jump is that of kernel/kexec_core.c and
 * arch/arm64/kernel/machine_kexec.c, plus two things HakiOS needs: no watchdog, and the screen left on, showing
 * cont_splash_region as the boot loader had it.
 *
 * Bound to one build of one kernel (HAKIOS_FOR, its "#1 SMP ..." of uname -v): it uses that kernel's inner structures.
 */
#include <linux/cpu.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/iommu.h>
#include <linux/kallsyms.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/proc_fs.h>
#include <linux/reboot.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/utsname.h>
#include <linux/vmalloc.h>
#include <asm/cacheflush.h>
#include <asm/mmu_context.h>
#include <asm/tlbflush.h>

#include "msm_drv.h"
#include "msm_gem.h"
#include "msm_kms.h"
#include "msm_mmu.h"
#include "freeze.h"
#include "hakios_kexec.h"

#undef pr_fmt
#define pr_fmt(fmt) "hakios: " fmt

/* of linux/kexec.h, for relocate_kernel.S */
#define DESTINATION	1
#define INDIRECTION	2
#define DONE		4
#define SOURCE		8

/* jump.S knows this layout */
struct last {
	u64 head, start, relocate;
	u64 tables, tables_to, tables_end;
	u64 bank, ttbr0;
	u64 picture, picture_end;
	u64 log;
};

extern const u8 hakios_last[], hakios_last_end[], arm64_relocate_new_kernel[];
extern const unsigned long arm64_relocate_new_kernel_size;

/* not exported */
static void (*f_restart_prepare)(char *);
static void (*f_migrate)(void);
static void (*f_hotplug_enable)(void);
static int (*f_cpus_down)(int);
static void (*f_wakeup_clear)(bool);
static bool (*f_stuck)(void);
static void (*f_flush)(void *, size_t);
static struct msm_gem_address_space *(*f_aspace)(struct drm_device *, unsigned int);
static u32 (*f_fb_iova)(struct drm_framebuffer *, struct msm_gem_address_space *, int);
static int (*f_domain_attr)(struct iommu_domain *, enum iommu_attr, void *);

#define NAMES \
	X(f_restart_prepare, "kernel_restart_prepare") X(f_migrate, "migrate_to_reboot_cpu") \
	X(f_hotplug_enable, "cpu_hotplug_enable") X(f_cpus_down, "freeze_secondary_cpus") \
	X(f_stuck, "cpus_are_stuck_in_kernel") X(f_flush, "__flush_dcache_area") \
	X(f_aspace, "msm_gem_smmu_address_space_get") X(f_fb_iova, "msm_framebuffer_iova") \
	X(f_domain_attr, "iommu_domain_get_attr") X(f_patch, "aarch64_insn_patch_text") \
	X(f_wakeup_clear, "pm_wakeup_clear")

static int (*f_patch)(void *[], u32[], int);

static DEFINE_MUTEX(lock);
static LIST_HEAD(kept);			/* pages of what is loaded */
static struct hakios_load plan;		/* segments == 0: nothing is loaded */
static struct { u64 lo, hi; } splash;
static u64 *list, list_head;		/* where the next entry goes */
static int list_left;
static struct last *last;
static void *code, *relocate, *tables;
static u64 *pgd, *pmd, *pte;
static void __iomem *watchdog;
static u64 console_log;		/* where Android keeps its log over a restart, 0: not found */

/*
 * fs/eventpoll.c of 17.0-20261125 leaves epi->ws as the memory was, for a timerfd that is watched with EPOLLWAKEUP. When the
 * program ends, a wakeup source that is long gone is unregistered, and the kernel panics: with all of Android ending at
 * once, sooner or later it does (it did on the phone). So nothing is unregistered while something is loaded: the function
 * returns at once. What it leaves behind is a little memory. 17.0-20261209 has this corrected; it does no harm there.
 */
#define RET	0xd65f03c0
static u32 guarded;			/* the instruction that was there, 0: not guarded */

static int guard(bool on)
{
	void *at = wakeup_source_unregister;
	u32 now = le32_to_cpu(*(__le32 *)at), to = on ? RET : guarded;
	int r;

	if (on == !!guarded)
		return 0;
	get_online_cpus();
	r = f_patch(&at, &to, 1);
	put_online_cpus();
	if (!r)
		guarded = on ? now : 0;
	pr_emerg("wakeup sources %s: %d\n", on ? "kept" : "as before", r);
	return r;
}

/* The console's part of the ramoops memory, as fs/pstore/ram.c divides it: jump.S and U-Boot go on writing there. */
static void find_log(void)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, "ramoops");
	u32 console = 0, ftrace = 0, pmsg = 0, sig, begin, size;
	struct resource r;
	u32 __iomem *at;

	if (!np || of_address_to_resource(np, 0, &r) || of_property_read_u32(np, "console-size", &console))
		return;
	of_property_read_u32(np, "ftrace-size", &ftrace);
	of_property_read_u32(np, "pmsg-size", &pmsg);
	if (console != 0x40000 || resource_size(&r) < (u64)console + ftrace + pmsg)
		return;
	r.start += resource_size(&r) - console - ftrace - pmsg;
	at = ioremap_wc(r.start, 12);
	if (!at)
		return;
	sig = readl(at);
	begin = readl(at + 1);
	size = readl(at + 2);
	iounmap(at);
	if (sig == 0x43474244 && begin < console - 12 && size <= console - 12)
		console_log = r.start;
}

static bool wanted(u64 lo, u64 hi)
{
	int i;

	if (lo < splash.hi && hi > splash.lo)
		return true;
	for (i = 0; i < plan.segments; i++)
		if (lo < plan.seg[i].mem + plan.seg[i].memsz && hi > plan.seg[i].mem)
			return true;
	return false;
}

/* Pages that nothing is written over on the way. Those in the way are held until the end, or they would come again. */
static void *pages(int order)
{
	LIST_HEAD(aside);
	struct page *p;

	while ((p = alloc_pages(GFP_KERNEL | __GFP_ZERO | __GFP_NOWARN | __GFP_NORETRY, order))) {
		set_page_private(p, order);
		if (!wanted(page_to_phys(p), page_to_phys(p) + (PAGE_SIZE << order)))
			break;
		list_add(&p->lru, &aside);
	}
	list_splice(&aside, &kept);
	if (!p)
		return NULL;
	list_add(&p->lru, &kept);
	return page_address(p);
}

static void unload(void)
{
	struct page *p, *n;

	guard(false);
	list_for_each_entry_safe(p, n, &kept, lru) {
		int order = page_private(p);

		list_del(&p->lru);
		set_page_private(p, 0);
		__free_pages(p, order);
	}
	plan.segments = 0;
	list = NULL;
	list_left = 0;
	last = NULL;
}

static int entry(u64 e)
{
	if (list_left <= 1) {
		u64 *more = pages(0);

		if (!more)
			return -ENOMEM;
		if (list)
			*list = virt_to_phys(more) | INDIRECTION;
		else
			list_head = virt_to_phys(more) | INDIRECTION;
		list = more;
		list_left = PAGE_SIZE / 8;
	}
	*list++ = e;
	list_left--;
	return 0;
}

static int load(const struct hakios_load *want)
{
	void *zero;
	u64 total = 0, at;
	int i, j, r;

	if (!want->segments || want->segments > HAKIOS_SEGMENTS || want->flags)
		return -EINVAL;
	for (i = 0; i < want->segments; i++) {
		const struct hakios_segment *s = &want->seg[i];

		if ((s->mem | s->memsz) & ~PAGE_MASK || !s->memsz || s->memsz > SZ_256M || s->bufsz > s->memsz ||
		    s->mem + s->memsz < s->mem || !pfn_valid(s->mem >> PAGE_SHIFT) ||
		    !pfn_valid((s->mem + s->memsz - 1) >> PAGE_SHIFT))
			return -EADDRNOTAVAIL;
		if (s->mem < splash.hi && s->mem + s->memsz > splash.lo)
			return -EADDRINUSE;
		for (j = 0; j < i; j++)
			if (s->mem < want->seg[j].mem + want->seg[j].memsz && s->mem + s->memsz > want->seg[j].mem)
				return -EINVAL;
		total += s->memsz;
	}
	if (total > SZ_256M)
		return -E2BIG;

	unload();
	plan = *want;
	r = -ENOMEM;
	last = pages(0);
	code = pages(0);
	relocate = pages(0);
	pgd = pages(0);
	pmd = pages(0);
	pte = pages(0);
	tables = pages(get_order(FREEZE_SIZE));
	zero = pages(0);
	if (!last || !code || !relocate || !pgd || !pmd || !pte || !tables || !zero)
		goto fail;
	f_flush(zero, PAGE_SIZE);
	for (i = 0; i < plan.segments; i++) {
		const struct hakios_segment *s = &plan.seg[i];

		r = entry(s->mem | DESTINATION);
		for (at = 0; !r && at < s->memsz; at += PAGE_SIZE) {
			void *p = zero;

			if (at < s->bufsz) {
				p = pages(0);
				if (!p) {
					r = -ENOMEM;
					break;
				}
				if (copy_from_user(p, u64_to_user_ptr(s->buf + at), min_t(u64, PAGE_SIZE, s->bufsz - at))) {
					r = -EFAULT;
					break;
				}
				f_flush(p, PAGE_SIZE);
			}
			r = entry(virt_to_phys(p) | SOURCE);
			cond_resched();
		}
		if (r)
			goto fail;
	}
	r = entry(DONE);
	if (r)
		goto fail;
	/* the pages of the list: all of them, wherever they are */
	{
		struct page *p;

		list_for_each_entry(p, &kept, lru)
			f_flush(page_address(p), PAGE_SIZE << page_private(p));
	}
	r = guard(true);
	if (r)
		goto fail;
	return 0;
fail:
	unload();
	return r;
}

static int any(struct device *dev, void *data)
{
	return 1;
}

/*
 * One plain picture of the boot loader's shape has to be on the screen (hakios-start puts it there). From then on Android
 * draws no more, its driver does not switch the screen off, and last tells jump.S how to exchange the memory behind it.
 */
static int keep_screen(void)
{
	struct device_driver *drv = driver_find("msm_drm", &platform_bus_type);
	struct device *dev = drv ? driver_find_device(drv, NULL, NULL, any) : NULL;
	struct drm_device *ddev = dev ? dev_get_drvdata(dev) : NULL;
	struct msm_drm_private *priv;
	struct msm_gem_address_space *aspace;
	struct drm_framebuffer *fb = NULL;
	struct iommu_domain *domain;
	struct device_node *np;
	struct resource smmu;
	struct drm_plane *plane;
	struct drm_crtc *crtc;
	void __iomem *regs = NULL;
	int crtcs = 0, planes = 0, bank = -1, r = -ENODEV;
	u64 ttbr0 = 0, now, iova, tables_to;
	u32 id1, shift;
	size_t size;

	if (!ddev || !ddev->dev_private || !splash.hi)
		return -ENODEV;
	priv = ddev->dev_private;
	drm_modeset_lock_all(ddev);
	drm_for_each_crtc(crtc, ddev)
		crtcs += crtc->state && crtc->state->active;
	drm_for_each_plane(plane, ddev) {
		if (plane->state && plane->state->crtc && plane->state->fb) {
			fb = plane->state->fb;
			planes++;
		}
	}
	r = -EINVAL;
	if (crtcs != 1 || planes != 1 || fb->modifier || fb->format->format != DRM_FORMAT_XRGB8888 || fb->offsets[0] ||
	    fb->width != 1080 || fb->height != 2460 || fb->pitches[0] != 1080 * 4)
		goto out;
	size = PAGE_ALIGN((size_t)fb->pitches[0] * fb->height);
	tables_to = (splash.hi & PAGE_MASK) - FREEZE_SIZE;
	if (splash.lo + size > tables_to)
		goto out;
	aspace = f_aspace(ddev, MSM_SMMU_DOMAIN_UNSECURE);
	if (IS_ERR_OR_NULL(aspace) || !ddev->dev || !ddev->dev->iommu_group)
		goto out;
	/* this address space hangs on the display itself: its mmu->funcs->get_dev() is NULL (msm_smmu_device_create()) */
	domain = iommu_get_domain_for_dev(ddev->dev);
	if (!domain || !domain->ops->enable_config_clocks)
		goto out;
	iova = f_fb_iova(fb, aspace, 0);
	pr_emerg("picture at %#llx\n", iova);

	/* where its registers are: as arm-smmu.c finds it */
	r = -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "qcom,qsmmu-v500");
	if (!np || of_address_to_resource(np, 0, &smmu) || f_domain_attr(domain, DOMAIN_ATTR_CONTEXT_BANK, &bank) ||
	    f_domain_attr(domain, DOMAIN_ATTR_TTBR0, &ttbr0) || bank < 0 || bank > 127)
		goto out;
	regs = ioremap(smmu.start, resource_size(&smmu));
	if (!regs)
		goto out;
	/* neither is ever given back */
	pm_runtime_get_sync(ddev->dev);
	if (domain->ops->enable_config_clocks(domain))
		goto out;
	id1 = readl_relaxed(regs + 0x24);
	shift = id1 >> 31 ? 16 : 12;
	last->bank = resource_size(&smmu) / 2 + ((u64)bank << shift);
	if (last->bank + 0x1000 > resource_size(&smmu))
		goto out;
	pr_emerg("reading context bank %d\n", bank);
	now = readq_relaxed(regs + last->bank + 0x20);
	r = -EPERM;
	if ((now ^ ttbr0) & FREEZE_OA)
		goto out;
	r = freeze_tables(now, readl_relaxed(regs + last->bank + 0x30), iova, size, splash.lo, tables_to, tables);
	if (r)
		goto out;
	f_flush(tables, FREEZE_SIZE);
	last->bank += smmu.start;
	last->ttbr0 = (now & ~FREEZE_OA) | tables_to;
	last->tables_to = tables_to;
	last->tables_end = tables_to + FREEZE_SIZE;
	last->picture = splash.lo;
	last->picture_end = splash.lo + size;
	last->tables = virt_to_phys(tables);
	priv->shutdown_in_progress = true;
	to_platform_driver(drv)->shutdown = NULL;
out:
	drm_modeset_unlock_all(ddev);
	if (regs)
		iounmap(regs);
	pr_emerg("%d screens, %d planes, context bank %d: %d\n", crtcs, planes, bank, r);
	return r;
}

static void map_code(void)
{
	u64 at = virt_to_phys(code);

	/* valid, normal memory, inner shareable, accessed, read-only, not for EL0 */
	pte[at >> 12 & 511] = at | 3 | PTE_ATTRINDX(MT_NORMAL) | PTE_SHARED | PTE_AF | PTE_RDONLY | PTE_UXN;
	pmd[at >> 21 & 511] = virt_to_phys(pte) | 3;
	pgd[at >> 30 & 511] = virt_to_phys(pmd) | 3;
}

static int jump(bool screen)
{
	void (*go)(u64);
	size_t n = hakios_last_end - hakios_last;
	int r, tries;

	if (!plan.segments || PAGE_SIZE != SZ_4K || VA_BITS != 39 || n > PAGE_SIZE || arm64_relocate_new_kernel_size > PAGE_SIZE ||
	    virt_to_phys(code) >> 39)
		return -EINVAL;
	if (f_stuck())
		return -EBUSY;
	memset(last, 0, sizeof(*last));
	if (screen) {
		r = keep_screen();
		if (r)
			return r;
	}
	last->head = list_head;
	last->log = console_log;
	last->start = plan.start;
	last->relocate = virt_to_phys(relocate);
	memcpy(code, hakios_last, n);
	memcpy(relocate, arm64_relocate_new_kernel, arm64_relocate_new_kernel_size);
	map_code();
	f_flush(last, PAGE_SIZE);
	f_flush(code, PAGE_SIZE);
	f_flush(relocate, PAGE_SIZE);
	f_flush(pgd, PAGE_SIZE);
	f_flush(pmd, PAGE_SIZE);
	f_flush(pte, PAGE_SIZE);
	go = (void *)(uintptr_t)virt_to_phys(code);

	pr_emerg("drivers off\n");
	f_restart_prepare(NULL);
	f_migrate();
	f_hotplug_enable();
	pr_emerg("jumping\n");
	/* machine_shutdown() tries once, and gives up if anything wants to wake the phone. Here nothing is going to sleep. */
	for (tries = 1; num_online_cpus() > 1; tries++) {
		f_wakeup_clear(true);
		r = f_cpus_down(0);
		if (num_online_cpus() == 1)
			break;
		pr_emerg("try %d: %d processors left: %d\n", tries, num_online_cpus(), r);
		if (tries == 20)
			panic("hakios: the other processors do not stop");
		msleep(50);
	}
	pr_emerg("one processor left, watchdog %s, log at %#llx\n", watchdog ? "off" : "not found", console_log);
	local_irq_disable();
	if (watchdog) {
		writel(0, watchdog + 8);
		mb();
	}
	asm volatile("msr daifset, #0xf" ::: "memory");
	asm volatile("ic ialluis; dsb ish; isb");
	cpu_set_reserved_ttbr0();
	local_flush_tlb_all();
	write_sysreg(virt_to_phys(pgd), ttbr0_el1);
	isb();
	go(virt_to_phys(last));
	BUG();
}

static long ctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct hakios_load want;
	long r;

	if (!capable(CAP_SYS_BOOT))
		return -EPERM;
	if (mutex_lock_interruptible(&lock))
		return -EINTR;
	switch (cmd) {
	case HAKIOS_LOAD:
		r = copy_from_user(&want, (void __user *)arg, sizeof(want)) ? -EFAULT : load(&want);
		break;
	case HAKIOS_UNLOAD:
		unload();
		r = 0;
		break;
	case HAKIOS_JUMP:
		r = jump(arg & 1);
		break;
	default:
		r = -ENOTTY;
	}
	mutex_unlock(&lock);
	return r;
}

static const struct file_operations fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ctl,
};

static int __init start(void)
{
	struct device_node *np;
	struct resource r;

	if (strcmp(init_uts_ns.name.version, HAKIOS_FOR)) {
		pr_err("made for another kernel: %s\n", HAKIOS_FOR);
		return -ENOEXEC;
	}
#define X(f, name) do { f = (void *)kallsyms_lookup_name(name); if (!f) { pr_err("no %s\n", name); return -ENOENT; } } while (0);
	NAMES
#undef X
	np = of_find_node_by_name(NULL, "cont_splash_region");
	if (np && !of_address_to_resource(np, 0, &r)) {
		splash.lo = r.start;
		splash.hi = r.end + 1;
	}
	find_log();
	np = of_find_compatible_node(NULL, NULL, "qcom,msm-watchdog");
	if (np) {
		watchdog = of_iomap(np, 0);
		if (!watchdog)
			return -ENXIO;
	}
	if (!proc_create("hakios_kexec", 0600, NULL, &fops)) {
		if (watchdog)
			iounmap(watchdog);
		return -ENOMEM;
	}
	return 0;
}

static void __exit stop(void)
{
	remove_proc_entry("hakios_kexec", NULL);
	unload();
	if (watchdog)
		iounmap(watchdog);
}

module_init(start);
module_exit(stop);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("kexec for the Moto G60's PixelOS kernel, to start HakiOS");

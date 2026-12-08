/*
 * altvdo: locate the DisplayPort alt-mode VDO that the glasses advertise to the
 * host, and optionally rewrite it.
 *
 * Why: the host picks the pin assignment from the VDO we answer Discover Modes
 * with.  DT says 0x0405 (pin assignment C, 4 DP lanes) and that value is copied
 * into the altmode struct at probe time (~0.37 s), long before userspace, so the
 * only runtime lever is that copy.  The boot image is off limits (no UART, OTRA
 * signature unknown) and every "graceful" teardown of the live DP link
 * (unbind, mode1/active=no, Attention/USB-config-request) reboots the glasses.
 *
 * Method: one pass over RAM; report every page that holds both the typec device
 * name ("port0-partner") and an aligned u32 0x00000405 - that is the altmode
 * object the sysfs "vdo" attribute reads from.
 *
 *   insmod altvdo.ko                                  report only, never writes
 *   insmod altvdo.ko do_write=1 addr=0x... new_vdo=0x00000c05
 *
 * The write is a single u32 at an address taken from the dump, and its effect is
 * verifiable without trusting this module:
 *   cat /sys/bus/typec/devices/port0-partner.0/vdo
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/string.h>
#include <linux/mm.h>
#include <linux/uaccess.h>

static unsigned long phys_base = 0x20000000UL;
static unsigned long phys_size = 0x13000000UL;	/* 0x20000000..0x33000000 (304 MB) */
module_param(phys_base, ulong, 0444);
module_param(phys_size, ulong, 0444);

static char needle[24] = "port0-partner";
module_param_string(needle, needle, sizeof(needle), 0444);

static unsigned long w_addr;
static u32 new_vdo = 0x00000c05;
static int do_write;
module_param(w_addr, ulong, 0444);
module_param(new_vdo, uint, 0444);
module_param(do_write, int, 0444);

#define PAGE_SZ		4096
#define MAX_HIT		12
#define OLD_VDO		0x00000405u

static u8 page[PAGE_SZ] __aligned(8);

static void dump(size_t pos)
{
	size_t start = pos > 160 ? pos - 160 : 0;
	size_t end = pos + 160 < PAGE_SZ ? pos + 160 : PAGE_SZ;
	size_t i;

	for (i = start; i + 16 <= end; i += 16)
		pr_info("altvdo: %s%04zx: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x\n",
			(i <= pos && pos < i + 16) ? ">" : " ", i,
			page[i], page[i + 1], page[i + 2], page[i + 3], page[i + 4], page[i + 5], page[i + 6], page[i + 7],
			page[i + 8], page[i + 9], page[i + 10], page[i + 11], page[i + 12], page[i + 13], page[i + 14], page[i + 15]);
}

static bool has_needle(const u8 *p, size_t len)
{
	size_t nlen = strlen(needle);
	size_t i;

	for (i = 0; i + nlen <= len; i++)
		if (!memcmp(p + i, needle, nlen))
			return true;
	return false;
}

static void scan(void)
{
	unsigned long off;
	int hits = 0, pages_with_name = 0;

	for (off = 0; off + PAGE_SZ <= phys_size && hits < MAX_HIT; off += PAGE_SZ) {
		size_t pos, npos = 0;
		bool name;
		int vdos = 0;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		name = has_needle(page, PAGE_SZ);
		if (name) {
			size_t nlen = strlen(needle);
			size_t i;

			pages_with_name++;
			for (i = 0; i + nlen <= PAGE_SZ; i++)
				if (!memcmp(page + i, needle, nlen)) {
					npos = i;
					break;
				}
		}
		for (pos = 0; pos + 4 <= PAGE_SZ; pos += 4) {
			u32 v = page[pos] | (page[pos + 1] << 8) |
				(page[pos + 2] << 16) | ((u32)page[pos + 3] << 24);

			if (v != OLD_VDO)
				continue;
			vdos++;
			if (!name)
				continue;
			pr_info("altvdo: [%d] vdo 0x405 at phys %08lx (page %08lx + %zu), name at +%zu\n",
				hits, phys_base + off + pos, phys_base + off, pos, npos);
			dump(pos);
			if (++hits >= MAX_HIT)
				break;
		}
		if (name && !vdos)
			pr_info("altvdo: page %08lx has the name at +%zu but no 0x405\n",
				phys_base + off, npos);
	}
	pr_info("altvdo: scan done: %d hit(s), %d page(s) with the name\n", hits, pages_with_name);
}

static int __init altvdo_init(void)
{
	pr_info("altvdo: scan %08lx..%08lx needle=\"%s\" do_write=%d\n",
		phys_base, phys_base + phys_size, needle, do_write);

	scan();

	if (do_write && w_addr) {
		u32 cur = 0;
		void *va = __va(w_addr);
		int r;

		if (probe_kernel_read(&cur, va, sizeof(cur))) {
			pr_err("altvdo: cannot read %08lx\n", w_addr);
			return -EAGAIN;
		}
		r = probe_kernel_write(va, &new_vdo, sizeof(new_vdo));
		pr_info("altvdo: write %08lx: %08x -> %08x rc=%d\n", w_addr, cur, new_vdo, r);
		pr_info("altvdo: verify: cat /sys/bus/typec/devices/port0-partner.0/vdo\n");
	}
	return -EAGAIN;		/* report only, the module never stays loaded */
}

static void __exit altvdo_exit(void)
{
}

module_init(altvdo_init);
module_exit(altvdo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Locate/rewrite the DP alt-mode VDO of the XREAL One Pro at runtime");

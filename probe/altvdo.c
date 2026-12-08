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
 * Method (deterministic, no pattern guessing on the VDO itself):
 *   1. find the typec altmode device name string ("port0-partner.0") in RAM;
 *   2. find kernel pointers to it - that is dev.kobj.name inside struct device,
 *      i.e. inside the altmode object that the sysfs "vdo" attribute reads;
 *   3. dump the object around each pointer so the vdo field can be identified.
 *
 *   insmod altvdo.ko                     report only, never writes
 *   insmod altvdo.ko do_write=1 addr=0x... new_vdo=0x00000c05
 *
 * The write is a single u32 at an address taken from the dump above, and its
 * effect is verifiable without trusting this module:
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
#define MAX_STR		8
#define MAX_HIT		8
#define KPTR_MASK	0xffffff0000000000ULL

static u8 page[PAGE_SZ] __aligned(8);
static unsigned long str_va[MAX_STR];
static int nstr;

static bool kernel_ptr(u64 v)
{
	return (v & KPTR_MASK) == KPTR_MASK;
}

static void dump(const u8 *p, size_t len, size_t pos, const char *tag)
{
	size_t start = pos > 192 ? pos - 192 : 0;
	size_t end = pos + 192 < len ? pos + 192 : len;
	size_t i;

	pr_info("altvdo: --- %s around %zu\n", tag, pos);
	for (i = start; i + 16 <= end; i += 16)
		pr_info("altvdo: %s%04zx: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x\n",
			(i <= pos && pos < i + 16) ? ">" : " ", i,
			p[i], p[i + 1], p[i + 2], p[i + 3], p[i + 4], p[i + 5], p[i + 6], p[i + 7],
			p[i + 8], p[i + 9], p[i + 10], p[i + 11], p[i + 12], p[i + 13], p[i + 14], p[i + 15]);
}

/* pass 1: where does the device name string live */
static void find_strings(void)
{
	unsigned long off;
	size_t nlen = strlen(needle);

	nstr = 0;
	for (off = 0; off + PAGE_SZ <= phys_size && nstr < MAX_STR; off += PAGE_SZ) {
		size_t pos;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		for (pos = 0; pos + nlen <= PAGE_SZ; pos += 1) {
			if (memcmp(page + pos, needle, nlen))
				continue;
			str_va[nstr] = (unsigned long)__va(phys_base + off + pos);
			pr_info("altvdo: string \"%s\" at phys %08lx va %016lx\n",
				needle, phys_base + off + pos, str_va[nstr]);
			nstr++;
			if (nstr >= MAX_STR)
				break;
		}
	}
	pr_info("altvdo: pass 1 done, %d string(s)\n", nstr);
}

/* pass 2: who points at it (dev.kobj.name), i.e. the altmode object */
static void find_pointers(void)
{
	unsigned long off;
	int hits = 0;

	if (!nstr)
		return;

	for (off = 0; off + PAGE_SZ <= phys_size && hits < MAX_HIT; off += PAGE_SZ) {
		int s;
		size_t pos;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		for (s = 0; s < nstr; s++) {
			for (pos = 0; pos + 8 <= PAGE_SZ; pos += 8) {
				u64 v = 0;
				int k;

				for (k = 7; k >= 0; k--)
					v = (v << 8) | page[pos + k];
				if (v != (u64)str_va[s])
					continue;
				pr_info("altvdo: [%d] pointer to string at phys %08lx (va %016lx)\n",
					hits, phys_base + off + pos, __va(phys_base + off + pos));
				dump(page, PAGE_SZ, pos, "object");
				if (++hits >= MAX_HIT)
					break;
			}
			if (hits >= MAX_HIT)
				break;
		}
	}
	pr_info("altvdo: pass 2 done, %d pointer(s)\n", hits > MAX_HIT ? MAX_HIT : hits);
}

static int __init altvdo_init(void)
{
	pr_info("altvdo: scan %08lx..%08lx needle=\"%s\" do_write=%d\n",
		phys_base, phys_base + phys_size, needle, do_write);

	find_strings();
	find_pointers();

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

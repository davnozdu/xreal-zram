/*
 * altvdo: locate the DisplayPort alt-mode VDO that the glasses advertise to the
 * host, inside the driver's parsed struct in RAM, and optionally rewrite it.
 *
 * Why: the host picks the pin assignment from the VDO we answer Discover Modes
 * with.  DT says 0x0405 (pin assignment C, 4 DP lanes) and that value is copied
 * into the altmode struct at probe time (~0.37 s), long before userspace, so the
 * only runtime lever is that copy.  The boot image is off limits (no UART, OTRA
 * signature unknown) and every "graceful" teardown of the live DP link
 * (unbind, mode1/active=no, Attention/USB-config-request) reboots the glasses.
 *
 *   insmod altvdo.ko                        report only: validated candidates
 *   insmod altvdo.ko do_write=1 idx=0       rewrite candidate 0 with new_vdo
 *   insmod altvdo.ko do_write=1 idx=0 new_vdo=0x00000c05
 *
 * Nothing is persistent: a reboot restores the DT value.  The effect is
 * verifiable without trusting this module at all:
 *   cat /sys/bus/typec/devices/port0-partner.0/vdo
 *
 * Candidate checks (all must hold, otherwise the module will not write):
 *   1. u32 == old_vdo, 4-byte aligned;
 *   2. u16 == 0xff01 (DisplayPort SVID) within +/-64 bytes;
 *   3. a kernel pointer within +/-320 bytes that resolves to a string starting
 *      with "port0-partner" (the typec altmode device name).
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

static u32 old_vdo = 0x00000405;
static u32 new_vdo = 0x00000c05;
static int do_write;
static int idx = -1;
module_param(old_vdo, uint, 0444);
module_param(new_vdo, uint, 0444);
module_param(do_write, int, 0444);
module_param(idx, int, 0444);

#define PAGE_SZ		4096
#define MAX_CAND	16
#define KPTR_MASK	0xffffff0000000000ULL

static u8 page[PAGE_SZ] __aligned(8);
static unsigned long cand_addr[MAX_CAND];
static int ncand;

static bool kernel_ptr(u64 v)
{
	return (v & KPTR_MASK) == KPTR_MASK;
}

/* does ptr point at a string that starts with the typec altmode device name? */
static bool name_at(u64 ptr)
{
	char buf[32];

	if (!kernel_ptr(ptr))
		return false;
	memset(buf, 0, sizeof(buf));
	if (probe_kernel_read(buf, (void *)ptr, sizeof(buf) - 1))
		return false;
	return !strncmp(buf, "port0-partner", 13);
}

static void dump(const u8 *p, size_t len, size_t pos)
{
	size_t start = pos > 96 ? pos - 96 : 0;
	size_t end = pos + 96 < len ? pos + 96 : len;
	size_t i;

	for (i = start; i + 16 <= end; i += 16)
		pr_info("altvdo:   %s%04zx: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x\n",
			i + 16 > pos && i <= pos ? ">" : " ",
			i, p[i], p[i + 1], p[i + 2], p[i + 3], p[i + 4], p[i + 5], p[i + 6], p[i + 7],
			p[i + 8], p[i + 9], p[i + 10], p[i + 11], p[i + 12], p[i + 13], p[i + 14], p[i + 15]);
}

/* full validation of one candidate inside the page buffer */
static bool validate(const u8 *p, size_t len, size_t pos, unsigned long addr)
{
	size_t lo, hi, i, svid_at = 0, ptr_at = 0;
	bool svid = false, ptr = false;

	lo = pos > 320 ? pos - 320 : 0;
	hi = pos + 320 < len ? pos + 320 : len;

	for (i = lo; i + 2 <= hi; i += 2) {
		u16 v = p[i] | (p[i + 1] << 8);

		if (v != 0xff01)
			continue;
		if (i + 2 > pos && i < pos + 4)
			continue;	/* the vdo itself, not the svid */
		if ((i > pos ? i - pos : pos - i) > 64)
			continue;
		svid = true;
		svid_at = i;
		break;
	}
	if (!svid)
		return false;

	for (i = lo; i + 8 <= hi; i += 8) {
		u64 v = 0;
		int k;

		for (k = 7; k >= 0; k--)
			v = (v << 8) | p[i + k];
		if (name_at(v)) {
			ptr = true;
			ptr_at = i;
			break;
		}
	}
	if (!ptr)
		return false;

	pr_info("altvdo:   checks passed at %016lx: svid at %+ld, name-ptr at %+ld\n",
		addr, (long)svid_at - (long)pos, (long)ptr_at - (long)pos);
	return true;
}

static void scan(void)
{
	unsigned long off;

	ncand = 0;
	for (off = 0; off + PAGE_SZ <= phys_size && ncand < MAX_CAND; off += PAGE_SZ) {
		void *va = __va(phys_base + off);
		size_t pos;

		if (probe_kernel_read(page, va, PAGE_SZ))
			continue;
		for (pos = 0; pos + 4 <= PAGE_SZ; pos += 4) {
			u32 v = page[pos] | (page[pos + 1] << 8) |
				(page[pos + 2] << 16) | ((u32)page[pos + 3] << 24);

			if (v != old_vdo)
				continue;
			if (!validate(page, PAGE_SZ, pos, phys_base + off + pos)) {
				pr_info("altvdo: %016lx value %08x but no svid/name nearby\n",
					phys_base + off + pos, v);
				continue;
			}
			cand_addr[ncand] = phys_base + off + pos;
			pr_info("altvdo: [%d] %016lx validated\n", ncand, cand_addr[ncand]);
			dump(page, PAGE_SZ, pos);
			ncand++;
			if (ncand >= MAX_CAND)
				break;
		}
	}
	pr_info("altvdo: scan done, %d candidate(s) in %08lx..%08lx\n",
		ncand, phys_base, phys_base + phys_size);
}

static int __init altvdo_init(void)
{
	pr_info("altvdo: scan %08lx..%08lx old_vdo=%08x new_vdo=%08x do_write=%d idx=%d\n",
		phys_base, phys_base + phys_size, old_vdo, new_vdo, do_write, idx);

	scan();

	if (!do_write || idx < 0 || idx >= ncand)
		return -EAGAIN;		/* report only; the module never stays */

	{
		unsigned long addr = cand_addr[idx];
		u32 cur = 0;
		void *va = __va(addr);
		int r;

		if (probe_kernel_read(&cur, va, sizeof(cur)) || cur != old_vdo) {
			pr_err("altvdo: [%d] %016lx is now %08x, refusing to write\n",
				idx, addr, cur);
			return -EAGAIN;
		}
		r = probe_kernel_write(va, &new_vdo, sizeof(new_vdo));
		pr_info("altvdo: [%d] %016lx %08x -> %08x write rc=%d\n",
			idx, addr, cur, new_vdo, r);
		pr_info("altvdo: verify with: cat /sys/bus/typec/devices/port0-partner.0/vdo\n");
	}
	return -EAGAIN;
}

static void __exit altvdo_exit(void)
{
}

module_init(altvdo_init);
module_exit(altvdo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Locate/rewrite the DP alt-mode VDO of the XREAL One Pro at runtime");

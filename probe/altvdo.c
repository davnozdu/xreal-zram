/*
 * altvdo: read-only localisation of the DisplayPort alt-mode object the glasses
 * answer the host's Discover Modes from (its vdo is 0x00000405 = pin assignment
 * C, 4 DP lanes - which is why the host takes every SuperSpeed pair and dwc3 is
 * left without lines).
 *
 * Two independent anchors, no writes at all:
 *   A. the typec altmode device name ("port0-partner.*") and the kernel pointers
 *      to it - that is dev.kobj.name inside the altmode object;
 *   B. pages holding both u32 0x00000405 and u16 0xff01 (the DP SVID), which is
 *      what struct typec_altmode looks like;
 *   C. the DT-shaped 4-byte order 00 00 04 05 next to the svid.
 *
 *   insmod altvdo.ko              report only
 *   insmod altvdo.ko needle=xxx
 *
 * Context: /dev/mem access and every teardown of the live DP link (driver
 * unbind, mode1/active=no, Attention/USB-config-request) reboots these glasses,
 * and there is no UART, so this probe never writes anything.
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

#define PAGE_SZ		4096
#define MAX_STR		64
#define MAX_HIT		16
#define OLD_VDO		0x00000405u
#define DP_SVID		0xff01u

static u8 page[PAGE_SZ] __aligned(8);
static unsigned long str_va[MAX_STR];
static int nstr;

static void dump(size_t pos)
{
	size_t start = pos > 64 ? pos - 64 : 0;
	size_t end = pos + 64 < PAGE_SZ ? pos + 64 : PAGE_SZ;
	size_t i;

	for (i = start; i + 16 <= end; i += 16)
		pr_info("altvdo: %s%04zx: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x\n",
			(i <= pos && pos < i + 16) ? ">" : " ", i,
			page[i], page[i + 1], page[i + 2], page[i + 3], page[i + 4], page[i + 5], page[i + 6], page[i + 7],
			page[i + 8], page[i + 9], page[i + 10], page[i + 11], page[i + 12], page[i + 13], page[i + 14], page[i + 15]);
}

static void find_strings(void)
{
	unsigned long off;
	size_t nlen = strlen(needle);

	nstr = 0;
	for (off = 0; off + PAGE_SZ <= phys_size && nstr < MAX_STR; off += PAGE_SZ) {
		size_t pos;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		for (pos = 0; pos + nlen <= PAGE_SZ; pos++) {
			if (memcmp(page + pos, needle, nlen))
				continue;
			str_va[nstr++] = (unsigned long)__va(phys_base + off + pos);
			if (nstr >= MAX_STR)
				break;
		}
	}
	pr_info("altvdo: pass A: %d name string(s)\n", nstr);
}

static void scan_pointers(void)
{
	unsigned long off;
	int hits = 0;

	for (off = 0; off + PAGE_SZ <= phys_size && hits < MAX_HIT; off += PAGE_SZ) {
		size_t pos;
		int s;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;

		for (s = 0; s < nstr; s++) {
			for (pos = 0; pos + 8 <= PAGE_SZ; pos += 8) {
				u64 v = 0;
				int k;
				size_t q, vdo_at = 0;
				bool vdo_here = false;

				for (k = 7; k >= 0; k--)
					v = (v << 8) | page[pos + k];
				if (v != (u64)str_va[s])
					continue;

				for (q = 0; q + 4 <= PAGE_SZ; q += 4) {
					u32 x = page[q] | (page[q + 1] << 8) |
						(page[q + 2] << 16) | ((u32)page[q + 3] << 24);

					if (x == OLD_VDO) {
						vdo_here = true;
						vdo_at = q;
						break;
					}
				}
				pr_info("altvdo: B[%d] ptr->name at %08lx (page+%zu), vdo 0x405 here: %d\n",
					hits, phys_base + off + pos, pos, vdo_here);
				if (vdo_here) {
					pr_info("altvdo:      vdo field at %08lx\n",
						phys_base + off + (unsigned long)vdo_at);
					dump(vdo_at);
				}
				if (++hits >= MAX_HIT)
					break;
			}
			if (hits >= MAX_HIT)
				break;
		}
	}
	pr_info("altvdo: pass B: %d pointer hit(s)\n", hits);
}

/* independent route: pages holding both the vdo and the DP svid */
static void scan_vdo_svid(void)
{
	unsigned long off;
	int found = 0;

	for (off = 0; off + PAGE_SZ <= phys_size && found < 8; off += PAGE_SZ) {
		size_t q, vdo_at = 0;
		bool vdo = false, svid = false;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		for (q = 0; q + 4 <= PAGE_SZ; q += 4) {
			u32 x = page[q] | (page[q + 1] << 8) |
				(page[q + 2] << 16) | ((u32)page[q + 3] << 24);
			u16 s = page[q + 2] | (page[q + 3] << 8);

			if (!vdo && x == OLD_VDO) {
				vdo = true;
				vdo_at = q;
			}
			if (s == DP_SVID)
				svid = true;
		}
		if (vdo && svid) {
			pr_info("altvdo: C[%d] page %08lx: vdo at +%zu and svid ff01\n",
				found, phys_base + off, vdo_at);
			dump(vdo_at);
			found++;
		}
	}
	pr_info("altvdo: pass C: %d page(s) with both\n", found);
}

/* independent route: DT order 00 00 04 05 next to an svid nearby */
static void scan_dt_order(void)
{
	static const u8 pat[4] = { 0x00, 0x00, 0x04, 0x05 };
	unsigned long off;
	int found = 0;

	for (off = 0; off + PAGE_SZ <= phys_size && found < 8; off += PAGE_SZ) {
		size_t q;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		for (q = 0; q + 4 <= PAGE_SZ; q++) {
			if (memcmp(page + q, pat, 4))
				continue;
			pr_info("altvdo: D[%d] DT-order vdo at %08lx\n",
				found, phys_base + off + q);
			dump(q);
			found++;
			break;
		}
	}
	pr_info("altvdo: pass D: %d hit(s)\n", found);
}

static int __init altvdo_init(void)
{
	pr_info("altvdo: read-only scan %08lx..%08lx needle=\"%s\"\n",
		phys_base, phys_base + phys_size, needle);

	find_strings();
	scan_pointers();
	scan_vdo_svid();
	scan_dt_order();

	return -EAGAIN;		/* report only, the module never stays loaded */
}

static void __exit altvdo_exit(void)
{
}

module_init(altvdo_init);
module_exit(altvdo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only localisation of the DP alt-mode VDO on the XREAL One Pro");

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
 * The value is not stored as a native u32 0x00000405 on this build, so the probe
 * searches raw byte patterns (default: DT order 00 00 04 05 and the DP SVID
 * ff 01) inside the pages that also hold the typec device name.
 *
 *   insmod altvdo.ko                      report only, never writes
 *   insmod altvdo.ko pat=00000405 pat2=ff01
 *   insmod altvdo.ko do_write=1 w_addr=0x... new_vdo=0x00000c05  (native u32, late)
 *   insmod altvdo.ko do_write=2                                 (rewrite in-run)
 *
 *   cat /sys/bus/typec/devices/port0-partner.0/vdo   <- independent check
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

static char pat_hex[24] = "00000405";
static char pat2_hex[24] = "3030303030343035";	/* "00000405" as ASCII */
static char wpat_hex[24] = "00000c05";
static char wpat2_hex[24] = "3030303030633035";	/* "00000c05" as ASCII */
module_param_string(pat, pat_hex, sizeof(pat_hex), 0444);
module_param_string(pat2, pat2_hex, sizeof(pat2_hex), 0444);
module_param_string(wpat, wpat_hex, sizeof(wpat_hex), 0444);
module_param_string(wpat2, wpat2_hex, sizeof(wpat2_hex), 0444);

static unsigned long w_addr;
static u32 new_vdo = 0x00000c05;
static int do_write;
module_param(w_addr, ulong, 0444);
module_param(new_vdo, uint, 0444);
module_param(do_write, int, 0444);

#define PAGE_SZ		4096
#define MAX_DUMP	10
#define MAX_PAGE	8

static u8 page[PAGE_SZ] __aligned(8);
static u8 pat_dt[8], pat2_dt[8], wpat_dt[8], wpat2_dt[8];
static size_t pat_len, pat2_len, wpat_len, wpat2_len;

static int hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static size_t parse_hex(const char *s, u8 *out, size_t max)
{
	size_t n = 0;

	while (s[0] && s[1] && n < max) {
		int hi = hexval(s[0]), lo = hexval(s[1]);

		if (hi < 0 || lo < 0)
			break;
		out[n++] = (hi << 4) | lo;
		s += 2;
	}
	return n;
}

static void dump(size_t pos)
{
	size_t start = pos > 96 ? pos - 96 : 0;
	size_t end = pos + 96 < PAGE_SZ ? pos + 96 : PAGE_SZ;
	size_t i;

	for (i = start; i + 16 <= end; i += 16)
		pr_info("altvdo: %s%04zx: %02x %02x %02x %02x %02x %02x %02x %02x  %02x %02x %02x %02x %02x %02x %02x %02x\n",
			(i <= pos && pos < i + 16) ? ">" : " ", i,
			page[i], page[i + 1], page[i + 2], page[i + 3], page[i + 4], page[i + 5], page[i + 6], page[i + 7],
			page[i + 8], page[i + 9], page[i + 10], page[i + 11], page[i + 12], page[i + 13], page[i + 14], page[i + 15]);
}

static size_t find(const u8 *p, size_t len, const u8 *needle_pat, size_t nlen, size_t from)
{
	size_t i;

	for (i = from; i + nlen <= len; i++)
		if (!memcmp(p + i, needle_pat, nlen))
			return i;
	return (size_t)-1;
}

static void scan(void)
{
	unsigned long off;
	int dumped = 0, pages = 0;

	for (off = 0; off + PAGE_SZ <= phys_size; off += PAGE_SZ) {
		size_t at;
		int np = 0, np2 = 0;

		if (probe_kernel_read(page, __va(phys_base + off), PAGE_SZ))
			continue;
		if (find(page, PAGE_SZ, (const u8 *)needle, strlen(needle), 0) == (size_t)-1)
			continue;
		at = find(page, PAGE_SZ, pat_dt, pat_len, 0);
		while (at != (size_t)-1 && np < 4) {
			np++;
			at = find(page, PAGE_SZ, pat_dt, pat_len, at + 1);
		}
		at = find(page, PAGE_SZ, pat2_dt, pat2_len, 0);
		while (at != (size_t)-1 && np2 < 4) {
			np2++;
			at = find(page, PAGE_SZ, pat2_dt, pat2_len, at + 1);
		}
		pages++;
		pr_info("altvdo: page %08lx: name yes, pat(%s) x%d, pat2(%s) x%d\n",
			phys_base + off, pat_hex, np, pat2_hex, np2);
		if (!np && !np2)
			continue;

		/* in-run rewrite: the object may move, so write while it is here */
		if (do_write == 2 && pat_len == wpat_len && wpat_len) {
			size_t p2 = find(page, PAGE_SZ, pat_dt, pat_len, 0);

			while (p2 != (size_t)-1) {
				int r = probe_kernel_write(__va(phys_base + off + p2),
							   wpat_dt, wpat_len);
				u8 chk[8];

				memset(chk, 0, sizeof(chk));
				probe_kernel_read(chk, __va(phys_base + off + p2), wpat_len);
				pr_info("altvdo:   rewrite pat at %08lx rc=%d -> %02x %02x %02x %02x\n",
					phys_base + off + p2, r, chk[0], chk[1], chk[2], chk[3]);
				p2 = find(page, PAGE_SZ, pat_dt, pat_len, p2 + wpat_len);
			}
		}
		if (do_write == 2 && pat2_len == wpat2_len && wpat2_len) {
			size_t p2 = find(page, PAGE_SZ, pat2_dt, pat2_len, 0);

			while (p2 != (size_t)-1) {
				int r = probe_kernel_write(__va(phys_base + off + p2),
							   wpat2_dt, wpat2_len);
				u8 chk[8];

				memset(chk, 0, sizeof(chk));
				probe_kernel_read(chk, __va(phys_base + off + p2), wpat2_len);
				pr_info("altvdo:   rewrite pat2 at %08lx rc=%d -> %c%c%c%c%c%c%c%c\n",
					phys_base + off + p2, r, chk[0], chk[1], chk[2], chk[3],
					chk[4], chk[5], chk[6], chk[7]);
				p2 = find(page, PAGE_SZ, pat2_dt, pat2_len, p2 + wpat2_len);
			}
		}
		if (dumped >= MAX_PAGE)
			continue;
		dumped++;
		at = find(page, PAGE_SZ, pat_dt, pat_len, 0);
		if (at != (size_t)-1) {
			pr_info("altvdo:   pat at +%zu (%08lx)\n", at, phys_base + off + at);
			dump(at);
		}
		if (dumped >= MAX_DUMP)
			break;
	}
	pr_info("altvdo: scan done: %d page(s) with the name, %d dumped\n", pages, dumped);
}

static int __init altvdo_init(void)
{
	pat_len = parse_hex(pat_hex, pat_dt, sizeof(pat_dt));
	pat2_len = parse_hex(pat2_hex, pat2_dt, sizeof(pat2_dt));
	wpat_len = parse_hex(wpat_hex, wpat_dt, sizeof(wpat_dt));
	wpat2_len = parse_hex(wpat2_hex, wpat2_dt, sizeof(wpat2_dt));
	pr_info("altvdo: scan %08lx..%08lx needle=\"%s\" pat=%s pat2=%s do_write=%d\n",
		phys_base, phys_base + phys_size, needle, pat_hex, pat2_hex, do_write);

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
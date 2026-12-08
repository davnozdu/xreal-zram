/*
 * altdev: reach the live struct typec_altmode of the DP sink by walking the
 * device tree (tcpc platform device -> children), not by scanning RAM.
 *
 * Why: value scans (0x405, "port0-partner", DT byte order) kept landing in
 * stack/sysfs buffers, and every blind write has cost a reboot of these glasses.
 * Here the anchor is a real struct device * obtained from the driver core, and
 * the struct fields are validated (svid 0xff01 + vdo 0x00000405 at a fixed
 * distance from it) before anything is touched.
 *
 *   insmod altdev.ko                  report only (default)
 *   insmod altdev.ko do_write=1 vdo_new=0x605
 *                                     rewrite the VDO field in place
 *
 * The module always returns -EAGAIN, so it is never left loaded.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/uaccess.h>

static char want_dev[32] = "port0-partner.0";
module_param_string(dev_name_param, want_dev, sizeof(want_dev), 0444);

static int do_write;
module_param(do_write, int, 0444);

static unsigned int vdo_new = 0x605;
module_param(vdo_new, uint, 0444);

#define OLD_VDO	0x00000405u
#define DP_SVID	0xff01u
#define SCAN_BACK 0x400

static struct device *target;

static int rd(unsigned long addr, void *buf, size_t len)
{
	return probe_kernel_read(buf, (void *)addr, len);
}

static int child_probe(struct device *dev, void *data)
{
	const char *n = dev_name(dev);

	if (n && !strncmp(n, want_dev, strlen(want_dev))) {
		target = dev;
		pr_info("altdev: FOUND child %s at %px\n", n, dev);
		return 1;	/* stop iteration */
	}
	pr_info("altdev:   child %s\n", n ? n : "(null)");
	return 0;
}

static int plat_probe(struct device *dev, void *data)
{
	const char *n = dev_name(dev);

	if (!n)
		return 0;
	/* the typec port/controller devices carry these names on this SoC */
	if (!strstr(n, "tcpc") && !strstr(n, "typec") && !strstr(n, "dp"))
		return 0;

	pr_info("altdev: platform dev %s\n", n);
	device_for_each_child(dev, NULL, child_probe);
	if (target)
		return 1;
	return 0;
}

static int __init altdev_init(void)
{
	unsigned long d;
	unsigned long found = 0;
	int i;

	pr_info("altdev: looking for %s (write=%d vdo_new=0x%x)\n",
		want_dev, do_write, vdo_new);

	bus_for_each_dev(&platform_bus_type, NULL, NULL, plat_probe);
	if (!target) {
		pr_err("altdev: %s not found among tcpc children\n", want_dev);
		return -EAGAIN;
	}

	d = (unsigned long)target;
	pr_info("altdev: scanning %d bytes below %px for svid 0x%04x + vdo 0x%08x\n",
		SCAN_BACK, target, DP_SVID, OLD_VDO);

	for (i = 0; i < SCAN_BACK; i += 2) {
		u16 svid = 0;
		u32 vdo = 0;
		unsigned long svid_addr = d - i;
		unsigned long vdo_addr = svid_addr + 4;
		u32 mode_before = 0, mode_after = 0;

		if (rd(svid_addr, &svid, sizeof(svid)))
			continue;
		if (svid != DP_SVID)
			continue;
		if (rd(vdo_addr, &vdo, sizeof(vdo)))
			continue;
		if (vdo != OLD_VDO)
			continue;

		rd(svid_addr - 4, &mode_before, 4);
		rd(vdo_addr + 4, &mode_after, 4);
		pr_info("altdev: candidate: svid@%px (dev-0x%x) vdo@%px = 0x%08x, "
			"u32 before=0x%x after=0x%x\n",
			(void *)svid_addr, i, (void *)vdo_addr, vdo,
			mode_before, mode_after);
		found = vdo_addr;
	}

	if (!found) {
		pr_err("altdev: no svid/vdo pair below %px\n", target);
		return -EAGAIN;
	}

	if (do_write) {
		u32 cur = 0;
		int rc;

		if (rd(found, &cur, 4) || cur != OLD_VDO) {
			pr_err("altdev: vdo changed under us (0x%x), not writing\n", cur);
			return -EAGAIN;
		}
		rc = probe_kernel_write((void *)found, &vdo_new, sizeof(vdo_new));
		pr_info("altdev: wrote 0x%08x at %px (was 0x%08x) rc=%d\n",
			vdo_new, (void *)found, cur, rc);
	}

	return -EAGAIN;
}

static void __exit altdev_exit(void)
{
}

module_init(altdev_init);
module_exit(altdev_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Find the DP sink altmode object via the driver core and patch its VDO");

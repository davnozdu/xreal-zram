/*
 * altdev: reach the live struct typec_altmode of the DP sink through the driver
 * core (recursive device walk), validate its fields, and rewrite the VDO only
 * when explicitly asked.
 *
 * Live topology on these glasses:
 *   /sys/devices/platform/soc/1204000.i2c2/i2c-2/2-0022/typec/port0/
 *       port0-partner/port0-partner.0
 * i.e. platform -> i2c client -> typec port -> partner -> altmode, so a plain
 * one-level child walk is not enough: recurse (depth limited) from every
 * platform device and match the altmode device name.
 *
 * Every attribute on the altmode device is read-only (0444), which is why this
 * has to go through memory at all.  Blind value scans have cost reboots before,
 * so the anchor is a struct device * obtained from the driver core, and the
 * write happens only when svid 0xff01 + vdo 0x00000405 sit next to each other
 * at a fixed distance from it.
 *
 *   insmod altdev.ko                     report only (default)
 *   insmod altdev.ko vdo_new=0x605 do_write=1
 *
 * Always returns -EAGAIN, never stays loaded.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/string.h>
#include <linux/uaccess.h>

static char want_dev[32] = "port0-partner.0";
module_param_string(dev_name_param, want_dev, sizeof(want_dev), 0444);

static int do_write;
module_param(do_write, int, 0444);

static unsigned int vdo_new = 0x605;
module_param(vdo_new, uint, 0444);

static unsigned long wraddr;
module_param(wraddr, ulong, 0444);
static unsigned int wrval;
static int hide_dp;
module_param(hide_dp, int, 0444);
module_param(wrval, uint, 0444);

static int dump;
module_param(dump, int, 0444);

static int max_depth = 6;
module_param(max_depth, int, 0444);

#define OLD_VDO		0x00000405u
#define DP_SVID		0xff01u
#define SCAN_RANGE	0x4000
#define MAX_PAIRS	8

static struct device *target;

static int rd(unsigned long addr, void *buf, size_t len)
{
	return probe_kernel_read(buf, (void *)addr, len);
}

static int name_matches(struct device *dev)
{
	const char *n = dev_name(dev);

	return n && !strncmp(n, want_dev, strlen(want_dev));
}

static int pair_scan(struct device *dev)
{
	unsigned long d = (unsigned long)dev;
	int i, found = 0;

	for (i = 0; i <= SCAN_RANGE; i += 2) {
		int dir;

		for (dir = 0; dir < 2; dir++) {
			unsigned long a = dir ? d + i : d - i;
			u16 svid = 0;
			u32 vdo = 0;
			u32 lone = 0;
			int order;

			/* order 0: svid then vdo, order 1: vdo then svid */
			for (order = 0; order < 2; order++) {
				unsigned long sa = order ? a + 4 : a;
				unsigned long va = order ? a : a + 4;

				if (rd(sa, &svid, sizeof(svid)) || svid != DP_SVID)
					continue;
				if (rd(va, &vdo, sizeof(vdo)) || vdo != OLD_VDO)
					continue;

				pr_info("altdev: PAIR dev%+d order%d svid@%px vdo@%px = 0x%08x\n",
					dir ? (int)i : -(int)i, order, (void *)sa,
					(void *)va, vdo);
				if (do_write && !rd(va, &lone, sizeof(lone)) && lone == OLD_VDO) {
					int rc = probe_kernel_write((void *)va, &vdo_new,
								    sizeof(vdo_new));

					pr_info("altdev: wrote 0x%08x at %px (was 0x%08x) rc=%d\n",
						vdo_new, (void *)va, lone, rc);
				}
				if (++found >= MAX_PAIRS)
					return found;
			}

			/* also report a lone vdo value, it tells us the struct is
			 * further away than the svid pair search assumes */
			if (!rd(a, &lone, sizeof(lone)) && lone == OLD_VDO) {
				int k;

				pr_info("altdev: vdo alone dev%+d at %px\n",
					dir ? (int)i : -(int)i, (void *)a);
				for (k = -4; k < 8; k++) {
					u32 w[2];

					if (rd(a + k * 8, w, sizeof(w)))
						break;
					pr_info("altdev:    %+5d %08x %08x\n",
						k * 8, w[0], w[1]);
				}
				if (++found >= MAX_PAIRS)
					return found;
			}
		}
	}
	return found;
}

struct walk_ctx {
	int depth;
	int stop;
	int found;
};

static int visit(struct device *dev, struct walk_ctx *ctx);

static int visit_cb(struct device *child, void *data)
{
	struct walk_ctx *ctx = data;

	if (visit(child, ctx))
		return 1;	/* stop this level */
	return 0;
}

static int visit(struct device *dev, struct walk_ctx *ctx)
{
	struct walk_ctx child_ctx;

	if (ctx->stop)
		return 1;
	if (name_matches(dev)) {
		target = dev;
		ctx->found = 1;
		ctx->stop = 1;
		pr_info("altdev: FOUND %s at %px (depth %d)\n",
			dev_name(dev), dev, ctx->depth);
		return 1;
	}
	if (ctx->depth >= max_depth)
		return 0;

	child_ctx.depth = ctx->depth + 1;
	child_ctx.stop = 0;
	child_ctx.found = 0;
	device_for_each_child(dev, &child_ctx, visit_cb);
	if (child_ctx.found) {
		ctx->found = 1;
		ctx->stop = 1;
		return 1;
	}
	return 0;
}

static int plat_cb(struct device *dev, void *data)
{
	struct walk_ctx *ctx = data;
	struct walk_ctx root;

	root.depth = 0;
	root.stop = 0;
	root.found = 0;
	visit(dev, &root);
	return root.found ? 1 : 0;
}

static int __init altdev_init(void)
{
	struct walk_ctx ctx;
	int pairs;

	pr_info("altdev: looking for %s, write=%d vdo_new=0x%x\n",
		want_dev, do_write, vdo_new);

	ctx.depth = 0;
	ctx.stop = 0;
	ctx.found = 0;
	bus_for_each_dev(&platform_bus_type, NULL, &ctx, plat_cb);

	if (!target) {
		pr_err("altdev: %s not found in the device tree\n", want_dev);
		return -EAGAIN;
	}

	if (dump) {
		int k;

		pr_info("altdev: dump around %px\n", target);
		for (k = -8; k < 16; k++) {
			u32 w[4];

			if (rd((unsigned long)target + k * 16, w, sizeof(w)))
				break;
			pr_info("altdev: %+5d %08x %08x %08x %08x\n",
				k * 16, w[0], w[1], w[2], w[3]);
		}
	}

	if (wraddr) {
		u32 old = 0;
		int rc;

		if (!rd(wraddr, &old, sizeof(old))) {
			rc = do_write ? probe_kernel_write((void *)wraddr, &wrval, sizeof(wrval)) : -EPERM;
			pr_info("altdev: wraddr %px was 0x%08x -> 0x%08x rc=%d\n",
				(void *)wraddr, old, wrval, rc);
		} else {
			pr_info("altdev: wraddr %px unreadable\n", (void *)wraddr);
		}
	}

	if (hide_dp) {
		unsigned long b = (unsigned long)target;
		int i, done = 0;

		/* observed layout: svid (0xff01) then 8 bytes later vdo (0x0405)
		 * right after the altmode device object; scan a small window and
		 * only touch a place that matches both values exactly */
		for (i = 0x40; i <= 0x800 && !done; i += 4) {
			u32 sv = 0, vd = 0;

			if (rd(b + i, &sv, sizeof(sv)) || rd(b + i + 8, &vd, sizeof(vd)))
				continue;
			if (sv != 0x0000ff01 && sv != 0x000001ff)
				continue;
			if (vd != 0x00000405 && vd != 0x05040000)
				continue;
			pr_info("altdev: hide_dp hit dev+0x%x svid=0x%08x vdo=0x%08x %s\n",
				i, sv, vd, do_write ? "writing" : "dry-run");
			if (!do_write)
				break;
			probe_kernel_write((void *)(b + i), &(u32){0}, sizeof(u32));
			probe_kernel_write((void *)(b + i + 8), &(u32){0}, sizeof(u32));
			pr_info("altdev: hide_dp done at dev+0x%x\n", i);
			done = 1;
			break;
		}
		if (!done)
			pr_info("altdev: hide_dp: no svid/vdo pattern found near %px\n", target);
	}

	pairs = pair_scan(target);
	if (!pairs)
		pr_err("altdev: no svid/vdo pair within 0x%x of %px\n",
		       SCAN_RANGE, target);
	else
		pr_info("altdev: %d pair(s) reported\n", pairs);

	return -EAGAIN;
}

static void __exit altdev_exit(void)
{
}

module_init(altdev_init);
module_exit(altdev_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Find the DP sink altmode object and patch its VDO");
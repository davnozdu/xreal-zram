/*
 * u3rst: inspect (and optionally deassert) the vendor's USB3 software reset that
 * gates the dwc3 controller.
 *
 * Why: /soc/typec_u3_sw_reset (driver "reset-artosyn") exists in the live DT and
 * the glue "artosyn-dwc3" prints "force disable usb2_using_dwc3", but the
 * dwc3@08100000 child carries no "resets" property at all.  If that reset is
 * held asserted, dwc3_core_init() polls DWC3_GCTL.CSftRst forever, which looks
 * exactly like what we see: insmod usb3en mode=1 freezes the box and the
 * hardware watchdog reboots it.
 *
 *   insmod u3rst.ko                    report only (status of the reset line)
 *   insmod u3rst.ko do_deassert=1      also deassert it (stays deasserted)
 *
 * Read-only by default; the module never stays loaded.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/reset.h>

static char node_path[64] = "/soc/typec_u3_sw_reset";
module_param_string(node, node_path, sizeof(node_path), 0444);

static char rst_id[32] = "";
module_param_string(id, rst_id, sizeof(rst_id), 0444);

static int do_deassert;
module_param(do_deassert, int, 0444);

static int __init u3rst_init(void)
{
	struct device_node *np;
	struct reset_control *rst;
	int st;

	np = of_find_node_by_path(node_path);
	if (!np) {
		pr_err("u3rst: node %s not found\n", node_path);
		return -EAGAIN;
	}
	pr_info("u3rst: node %s name=%s\n", node_path, np->name);

	rst = __of_reset_control_get(np, rst_id[0] ? rst_id : NULL, 0, 0);
	if (IS_ERR(rst)) {
		pr_err("u3rst: __of_reset_control_get(%s) failed: %ld\n",
		       rst_id[0] ? rst_id : "NULL", PTR_ERR(rst));
		of_node_put(np);
		return -EAGAIN;
	}

	st = reset_control_status(rst);
	pr_info("u3rst: reset %px status=%d (0=deasserted, 1=asserted)\n", rst, st);

	if (do_deassert) {
		int r = reset_control_deassert(rst);

		pr_info("u3rst: deassert rc=%d, status now=%d\n",
			r, reset_control_status(rst));
		/* deliberately not reset_control_put(): the line must stay released */
	} else {
		reset_control_put(rst);
	}

	of_node_put(np);
	return -EAGAIN;		/* report only, never stays loaded */
}

static void __exit u3rst_exit(void)
{
}

module_init(u3rst_init);
module_exit(u3rst_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Inspect/deassert the vendor USB3 software reset on the XREAL One Pro");

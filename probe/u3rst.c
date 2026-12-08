/*
 * u3rst: inspect (and optionally deassert) the vendor's USB3 reset lines that
 * gate the combo PHY / dwc3 core on the XREAL One Pro.
 *
 * Why: /soc/typec_u3_sw_reset ("artosyn,kuiper-typec-u3-rgu", a syscon-backed
 * reset controller, #reset-cells=1) is referenced from the combo PHY node
 * (resets = <&typec_u3_sw_reset 7 &typec_u3_sw_reset 11>) but NOT from the
 * dwc3@08100000 node, which has no "resets" property at all.  If one of those
 * lines holds the USB3 core in reset, dwc3_core_init() polls GCTL.CSftRst
 * forever - which is what we see: insmod usb3en mode=1 freezes the box and the
 * hardware watchdog reboots it.
 *
 *   insmod u3rst.ko                       report status of reset indexes 0..3
 *   insmod u3rst.ko mask=2 do_deassert=1  deassert index 1 (bit1); default mask=3
 *
 * Requests are shared, so an already-probed driver (the combo PHY) does not
 * conflict.  Read-only unless do_deassert=1, and the module never stays loaded.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/reset.h>

static char node_path[64] = "/soc/typec_combophy@0a0b0000";
module_param_string(node, node_path, sizeof(node_path), 0444);

static int mask = 0x3;		/* which reset indexes to act on */
module_param(mask, int, 0444);

static int do_deassert;
module_param(do_deassert, int, 0444);

static int __init u3rst_init(void)
{
	struct device_node *np;
	int i;

	np = of_find_node_by_path(node_path);
	if (!np) {
		pr_err("u3rst: node %s not found\n", node_path);
		return -EAGAIN;
	}
	pr_info("u3rst: consumer node %s (resets property: %s)\n", node_path,
		of_find_property(np, "resets", NULL) ? "yes" : "no");

	for (i = 0; i < 4; i++) {
		struct reset_control *rst;

		rst = __of_reset_control_get(np, NULL, i, 1 /* shared */);
		if (IS_ERR(rst)) {
			pr_info("u3rst: idx %d: get failed %ld\n", i, PTR_ERR(rst));
			continue;
		}
		pr_info("u3rst: idx %d: %px status=%d (0=deasserted, 1=asserted)\n",
			i, rst, reset_control_status(rst));

		if (do_deassert && (mask & (1 << i))) {
			int r = reset_control_deassert(rst);

			pr_info("u3rst: idx %d: deassert rc=%d, status now=%d\n",
				i, r, reset_control_status(rst));
			/* leave it released: do not put this reference */
			continue;
		}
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
MODULE_DESCRIPTION("Inspect/deassert the vendor USB3 reset lines on the XREAL One Pro");

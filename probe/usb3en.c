/*
 * usb3en: bring up the DT-disabled DWC3 (USB 3.0) controller of the
 * XREAL One Pro at runtime, without touching the boot image.
 *
 *   insmod usb3en.ko            mode=0: report only (no register access)
 *   insmod usb3en.ko mode=1     enable clocks, flip status, create the device
 *   insmod usb3en.ko mode=2     mode=1 but leave clocks alone
 *
 * The module always refuses to stay loaded (-EAGAIN); the platform device
 * it creates belongs to the OF core and lives until reboot.
 *
 * DT (live):  /soc/artosyn_dwc3@0809f000            arto,kuiper-dwc3 (glue, okay)
 *               usb@08080000   artosyn,kuiper-usb   dwc2, peripheral (okay, used now)
 *               dwc3@08100000  snps,dwc3            super-speed otg  (DISABLED)
 *                 phys = usb2-phy, usb3-phy (typec_combophy@0a0b0000)
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/string.h>

static int mode;
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "0=report, 1=enable clocks+create dwc3, 2=create dwc3 only");

#define DWC3_PATH  "/soc/artosyn_dwc3@0809f000/dwc3@08100000"
#define GLUE_PATH  "/soc/artosyn_dwc3@0809f000"

static char okay[] = "okay";

static void report_node(const char *tag, struct device_node *np)
{
	const char *st = NULL;
	struct platform_device *pd;

	if (!np) {
		pr_info("usb3en: %s: node not found\n", tag);
		return;
	}
	of_property_read_string(np, "status", &st);
	pd = of_find_device_by_node(np);
	pr_info("usb3en: %s: %s status=%s available=%d populated=%d pdev=%s drv=%s\n",
		tag, np->full_name, st ? st : "(none)", of_device_is_available(np),
		of_node_check_flag(np, OF_POPULATED),
		pd ? dev_name(&pd->dev) : "-",
		pd && pd->dev.driver ? pd->dev.driver->name : "-");
	if (pd)
		put_device(&pd->dev);
}

static void report_clocks(struct device_node *np, int enable)
{
	int i, n = of_count_phandle_with_args(np, "clocks", "#clock-cells");

	for (i = 0; i < n; i++) {
		const char *cname = NULL;
		struct clk *c = of_clk_get(np, i);

		of_property_read_string_index(np, "clock-names", i, &cname);
		if (IS_ERR(c)) {
			pr_info("usb3en: clk[%d] %s: error %ld\n", i, cname ? cname : "?", PTR_ERR(c));
			continue;
		}
		pr_info("usb3en: clk[%d] %s (%s): enabled=%d rate=%lu\n", i,
			cname ? cname : "?", __clk_get_name(c), __clk_is_enabled(c), clk_get_rate(c));
		if (enable && !__clk_is_enabled(c)) {
			int r = clk_prepare_enable(c);

			pr_info("usb3en: clk[%d] enable -> %d (now %d)\n", i, r, __clk_is_enabled(c));
			/* deliberately not released: the controller needs it from now on */
			continue;
		}
		clk_put(c);
	}
}

static void report_phys(struct device_node *np)
{
	int i, n = of_count_phandle_with_args(np, "phys", "#phy-cells");

	for (i = 0; i < n; i++) {
		struct of_phandle_args a;
		const char *pname = NULL;

		of_property_read_string_index(np, "phy-names", i, &pname);
		if (of_parse_phandle_with_args(np, "phys", "#phy-cells", i, &a))
			continue;
		report_node(pname ? pname : "phy", a.np);
		of_node_put(a.np);
	}
}

static int __init u3_init(void)
{
	struct device_node *dwc3 = of_find_node_by_path(DWC3_PATH);
	struct device_node *glue = of_find_node_by_path(GLUE_PATH);
	struct device_node *rst = of_find_node_by_path("/soc/typec_u3_sw_reset");
	struct platform_device *gpd, *npd;
	struct property *st;

	pr_info("usb3en: mode=%d\n", mode);
	report_node("glue", glue);
	report_node("dwc3", dwc3);
	report_node("u3-reset", rst);
	if (!dwc3 || !glue)
		goto out;
	report_phys(dwc3);
	report_clocks(dwc3, mode == 1);
	report_clocks(glue, 0);

	if (mode == 0)
		goto out;

	if (of_node_check_flag(dwc3, OF_POPULATED)) {
		pr_info("usb3en: dwc3 already populated, nothing to do\n");
		goto out;
	}
	st = of_find_property(dwc3, "status", NULL);
	if (!st) {
		pr_info("usb3en: no status property\n");
		goto out;
	}
	/* in place: value/length only, no OF_DYNAMIC needed */
	st->value = okay;
	st->length = sizeof(okay);
	pr_info("usb3en: status -> okay, available=%d\n", of_device_is_available(dwc3));

	gpd = of_find_device_by_node(glue);
	npd = of_platform_device_create(dwc3, NULL, gpd ? &gpd->dev : NULL);
	pr_info("usb3en: created %s, driver=%s\n", npd ? dev_name(&npd->dev) : "NULL",
		npd && npd->dev.driver ? npd->dev.driver->name : "-");
	if (gpd)
		put_device(&gpd->dev);
out:
	of_node_put(dwc3);
	of_node_put(glue);
	of_node_put(rst);
	return -EAGAIN;
}
module_init(u3_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("XREAL One Pro: runtime enable of the DT-disabled DWC3 USB3 controller");

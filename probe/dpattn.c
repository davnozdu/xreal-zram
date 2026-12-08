/*
 * dpattn: ask the Type-C host to leave the 4-lane DisplayPort configuration
 * (pin assignment C) for USB, so the SuperSpeed lanes become free for DWC3.
 *
 * DP alt mode lets the UFP_D (the glasses) send an Attention VDM carrying a
 * DP Status VDO.  Bit 5 "USB Configuration Request" asks the DFP to switch
 * the port to USB configuration.  Whether the host honours it is up to the
 * host (the Mac NAKed a plain Exit Mode).
 *
 *   insmod dpattn.ko                 dry=1: locate the altmode, print, send nothing
 *   insmod dpattn.ko dry=0           send Attention(status)
 *   insmod dpattn.ko dry=0 status=0x9a   e.g. restore: connected|enabled|HPD
 *
 * Load-and-refuse (-EAGAIN).  The typec core is the vendor's backport
 * (TCPM with usb_power_delivery); we only use the exported
 * typec_altmode_vdm() and generic driver-core lookups.
 *
 * DP Status VDO: [1:0] 10b = UFP_D connected, [2] power low, [3] enabled,
 * [4] multi-function preferred, [5] USB configuration request,
 * [6] exit DP mode request, [7] HPD state, [8] IRQ_HPD.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/string.h>

static int dry = 1;
module_param(dry, int, 0444);
static unsigned int status = 0x2a;	/* UFP_D connected | enabled | USB config request, HPD low */
module_param(status, uint, 0444);
/* SVID ff01, structured, SVDM v1.0 (as the vendor sends), obj pos 1, REQ, CMD 6 Attention */
static unsigned int header = 0xff018106;
module_param(header, uint, 0444);

extern int typec_altmode_vdm(void *adev, const u32 header, const u32 *vdo, int count);

static int match_name(struct device *dev, void *data)
{
	return !strcmp(dev_name(dev), (const char *)data);
}

static struct device *child(struct device *parent, const char *name)
{
	return parent ? device_find_child(parent, (void *)name, match_name) : NULL;
}

static int __init da_init(void)
{
	struct device *tcpc, *port, *partner, *alt;
	u32 vdo = status;
	int r;

	tcpc = bus_find_device_by_name(&i2c_bus_type, NULL, "2-0022");
	port = child(tcpc, "port0");
	partner = child(port, "port0-partner");
	alt = child(partner, "port0-partner.0");
	pr_info("dpattn: tcpc=%s port=%s partner=%s alt=%s drv=%s\n",
		tcpc ? dev_name(tcpc) : "-", port ? dev_name(port) : "-",
		partner ? dev_name(partner) : "-", alt ? dev_name(alt) : "-",
		alt && alt->driver ? alt->driver->name : "-");
	if (!alt) {
		r = -ENODEV;
		goto out;
	}
	pr_info("dpattn: %s Attention hdr=%08x status=%08x\n",
		dry ? "DRY, would send" : "sending", header, vdo);
	if (!dry) {
		/* struct typec_altmode starts with its struct device */
		r = typec_altmode_vdm(alt, header, &vdo, 2);
		pr_info("dpattn: typec_altmode_vdm -> %d\n", r);
	}
out:
	put_device(alt);
	put_device(partner);
	put_device(port);
	put_device(tcpc);
	return -EAGAIN;
}
module_init(da_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("XREAL One Pro: DP alt mode Attention with USB configuration request");

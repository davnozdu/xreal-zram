#!/bin/sh
# usb3-enable.sh - bring up the USB 3.0 (dwc3) controller and move the gadget onto it.
# Data-only mode: no DP expected, all four SuperSpeed pairs wanted for USB.
#
# Hard-won ordering rules:
#   * Only run with NO DP alt mode.  While DP is active the combo PHY sits in
#     "dp mode" (coconut_typec_comphy_set_mode 717 dp mode) and creating the
#     dwc3 child hangs the box: the dwc3 soft-reset poll never completes, then
#     panic and the hardware watchdog reboots.  Verified twice - with dwc2 bound
#     and with dwc2 unbound - so it is not a dwc2/PHY ownership conflict.
#   * usb3en.ko mode=0 only reports and is safe; mode=1 enables clocks and
#     creates the dwc3 platform device (this is the step that can hang).
#   * dwc2 does not have to be unbound first: the glue prints
#     "force disable usb2_using_dwc3", i.e. dwc3 is not meant to touch the shared
#     USB2 PHY (USB2 stays on dwc2).
#
# Everything is in RAM only: a reboot restores the DT and dwc2.
#
#   (setsid sh /usrdata/kmods/usb3-enable.sh >/dev/null 2>&1 &)
#   cat /usrdata/kmods/usb3-enable.log
K=${KM:-/usrdata/kmods}; LOG=${LOG:-$K/usb3-enable.log}
G=/sys/kernel/config/usb_gadget/g0
SV=/usr/usrdata/bin/runit/sv
UDC2=8080000.usb
svc() { SVDIR=/etc/services $SV "$@"; }

exec >>"$LOG" 2>&1
echo "== $(date) start uptime=$(cut -d' ' -f1 /proc/uptime)"
echo "before: udc=[$(ls /sys/class/udc | tr '\n' ' ')] bound=$(cat $G/UDC 2>/dev/null) extcon=$(cat /sys/class/extcon/extcon0/state 2>/dev/null)"

DP=$(cat /sys/class/extcon/extcon0/state 2>/dev/null)
case "$DP" in
*DP=1*)
	if [ -z "$FORCE" ]; then
		echo "DP alt mode active ($DP): the combo PHY is in DP mode, dwc3 probe hangs -> aborting."
		echo "Unplug from the DP host, or pass FORCE=1 if you accept a possible reboot."
		exit 1
	fi
	echo "DP alt mode active ($DP) but FORCE=1 -> continuing anyway"
	;;
esac

/sbin/insmod $K/usb3en.ko mode=1
echo "insmod usb3en rc=$?"
sleep 3
dmesg | grep -iE "usb3en|dwc3|dwc2" | tail -10
echo "udc now: [$(ls /sys/class/udc | tr '\n' ' ')]"

NEW=$(ls /sys/class/udc | grep -v "^$UDC2\$" | head -1)
if [ -z "$NEW" ]; then
	echo "no new UDC appeared -> dwc3 did not register, nothing changed"
	exit 1
fi
echo "new UDC: $NEW"

if [ -n "$NOBIND" ]; then
	# test only: prove the dwc3 controller probes without moving the gadget,
	# so the USB2 network (and our ssh) stays exactly where it is
	echo "NOBIND=1 -> leaving the gadget on $UDC2; dwc3 stays unbound"
	dmesg | grep -iE "dwc3" | tail -12
	cat /sys/class/udc/$NEW/state 2>/dev/null
	exit 0
fi

# let the vendor service bind it and configure the network by itself
svc restart usb_gadget_service
echo "service restart rc=$?"

i=0
while [ $i -lt 30 ]; do
	st=$(cat /sys/class/udc/$NEW/state 2>/dev/null)
	sp=$(cat /sys/class/udc/$NEW/current_speed 2>/dev/null)
	bd=$(cat $G/UDC 2>/dev/null)
	if [ "$st" = configured ]; then
		echo "OK: $NEW state=$st speed=$sp bound=$bd"
		ip -4 addr show 2>/dev/null | grep -A1 usb | tr '\n' ' '
		echo
		exit 0
	fi
	i=$((i + 1))
	sleep 1
done

echo "FAIL: $NEW state=$st speed=$sp bound=$bd -> rollback to dwc2"
svc down usb_gadget_service
echo "" > $G/UDC 2>/dev/null
if [ ! -d /sys/bus/platform/drivers/dwc2/$UDC2 ]; then
	echo $UDC2 > /sys/bus/platform/drivers/dwc2/bind 2>/dev/null
	echo "rebind dwc2 rc=$?"
fi
sleep 2
svc up usb_gadget_service
sleep 2
echo "rollback: udc=[$(ls /sys/class/udc | tr '\n' ' ')] bound=$(cat $G/UDC 2>/dev/null)"
exit 1
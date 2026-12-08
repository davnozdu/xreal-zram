#!/bin/sh
# usb3-try.sh - перенести USB-гаджет g0 с dwc2 (USB 2.0) на dwc3 (USB 3.0).
# Всё только в RAM: прошивка, DT и разделы не меняются, ребут = исходное состояние.
#
#   (setsid /usrdata/kmods/usb3-try.sh >/dev/null 2>&1 &)    запускать отвязанным:
#                                                            ssh идёт по этому же USB
#   cat /usrdata/usb3-try.log                                результат
#
# Только в режиме БЕЗ DisplayPort: dwc3 и dwc2 делят USB2 PHY, а USB3 идёт через
# комбо-PHY, который в DP-режиме занят под картинку. При активном DP - отказ.
#
# Откат: если новый UDC не дошёл до "configured" за $WAIT с, гаджет возвращается
# на dwc2; если и dwc2 не поднялся - перезагрузка (xreboot.sh).
KM=${KM:-/usrdata/kmods}
LOG=${LOG:-/usrdata/usb3-try.log}
G=/sys/kernel/config/usb_gadget/g0
OLD=8080000.usb
WAIT=${WAIT:-25}
DPMODE=/sys/class/typec/port0-partner/port0-partner.0/mode1/active

exec >>"$LOG" 2>&1
echo "=== $(date) usb3-try start (uptime $(cut -d' ' -f1 /proc/uptime))"

# FORCE=1 skips the DP check: for hosts that never use DP (data-only mode).
if [ -z "$FORCE" ] && [ -f "$DPMODE" ] && grep -q yes "$DPMODE"; then
	echo "DP alt mode active -> abort, nothing changed (FORCE=1 to override)"
	exit 1
fi
[ -d "$G" ] || { echo "no gadget g0 -> abort"; exit 1; }
echo "before: UDC=$(cat $G/UDC) $(for u in /sys/class/udc/*; do echo "$(basename $u):$(cat $u/state)/$(cat $u/current_speed)"; done)"

reboot_now() { echo "-> reboot"; sync; /usrdata/opt/xreboot.sh; exit 1; }

wait_cfg() { # udc seconds
	i=0
	while [ $i -lt "$2" ]; do
		[ "$(cat /sys/class/udc/$1/state 2>/dev/null)" = configured ] && return 0
		sleep 1; i=$((i + 1))
	done
	return 1
}

back_to_dwc2() {
	echo "rollback to $OLD"
	echo "" > $G/UDC 2>/dev/null
	echo $OLD > $G/UDC
	wait_cfg $OLD 15 && { echo "dwc2 configured again ($(cat /sys/class/udc/$OLD/current_speed))"; exit 1; }
	reboot_now
}

/sbin/insmod $KM/usb3en.ko mode=2
dmesg | grep -E 'usb3en|dwc3' | tail -8
sleep 2
NEW=$(ls /sys/class/udc | grep -v "^$OLD\$" | head -1)
if [ -z "$NEW" ]; then
	echo "no new UDC appeared"
	# the shared USB2 PHY may have been re-initialised under dwc2
	wait_cfg $OLD 10 && { echo "dwc2 still configured, nothing else changed"; exit 1; }
	back_to_dwc2
fi
echo "new UDC: $NEW"

echo "" > $G/UDC
echo "$NEW" > $G/UDC || back_to_dwc2
if wait_cfg "$NEW" "$WAIT"; then
	echo "OK: $NEW $(cat /sys/class/udc/$NEW/current_speed)"
	exit 0
fi
echo "$NEW not configured: state=$(cat /sys/class/udc/$NEW/state) speed=$(cat /sys/class/udc/$NEW/current_speed)"
back_to_dwc2

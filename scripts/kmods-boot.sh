#!/bin/sh
# Boot-time module loader, started in the background from /etc/init.d/swapfile.sh.
# Crash guard: .booting is left behind if the box dies while loading, and then
# the next boot skips everything (touch /usrdata/kmods/disable to skip by hand).
K=/usrdata/kmods
LOG=$K/boot.log
MODS=${MODS:-"pstore ramoops cifs"}
[ -e $K/disable ] && exit 0
# after a warm reset mppsvc_initpre.sh immediately forces a cold reboot via
# typec hard_reset: do nothing in that short-lived boot (it would trip the guard)
[ "$(cat /sys/kernel/xreal_resetinfo/resettype 2>/dev/null)" = "warm" ] && exit 0
if [ -e $K/.booting ]; then
	mv $K/.booting $K/disable
	echo "$(date) previous boot died while loading modules -> disabled" >> $LOG
	exit 0
fi
exec >> $LOG 2>&1
echo "== $(date) boot"
sleep 15
# the crash guard covers the module loads only: a power cut during the wait above
# (phone brown-out while booting) must not switch the loader off
touch $K/.booting; sync
# refuse to load anything if the kernel ABI does not match
/sbin/insmod $K/abigate.ko 2>/dev/null
dmesg | grep -q "abigate: PASS" || { echo "abigate FAIL -> nothing loaded"; rm -f $K/.booting; exit 1; }
for m in $MODS; do $K/kmod.sh load $m; done
mkdir -p /sys/fs/pstore; grep -q " /sys/fs/pstore " /proc/mounts || mount -t pstore pstore /sys/fs/pstore
KM=$K sh $K/zram-on.sh 256M
# measured +5..13 % sequential eMMC reads (players, file portal)
echo 512 > /sys/block/mmcblk0/queue/read_ahead_kb
# USB gadget (dwc2) interrupt: vendor initcore writes /proc/irq/223 - a stale
# number, the controller is on 225 and stays on CPU0 with the rest of the system.
# CPU2 for the IRQ + RPS on CPU3: glasses->host TCP 193 -> 220 Mbit/s at 504 MHz.
for i in $(awk -F: '/8080000.usb/{print $1}' /proc/interrupts); do echo 4 > /proc/irq/$i/smp_affinity; done
for q in /sys/class/net/usb*/queues/rx-*/rps_cpus; do echo 8 > $q; done
sleep 5; rm -f $K/.booting; sync
echo "ok"

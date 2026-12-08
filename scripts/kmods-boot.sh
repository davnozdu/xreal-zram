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
touch $K/.booting; sync
exec >> $LOG 2>&1
echo "== $(date) boot"
sleep 15
# refuse to load anything if the kernel ABI does not match
/sbin/insmod $K/abigate.ko 2>/dev/null
dmesg | grep -q "abigate: PASS" || { echo "abigate FAIL -> nothing loaded"; rm -f $K/.booting; exit 1; }
for m in $MODS; do $K/kmod.sh load $m; done
mkdir -p /sys/fs/pstore; grep -q " /sys/fs/pstore " /proc/mounts || mount -t pstore pstore /sys/fs/pstore
KM=$K sh $K/zram-on.sh 256M
# measured +5..13 % sequential eMMC reads (players, file portal)
echo 512 > /sys/block/mmcblk0/queue/read_ahead_kb
sleep 5; rm -f $K/.booting; sync
echo "ok"

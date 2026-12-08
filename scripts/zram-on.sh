#!/bin/sh
# Enable zram swap on XREAL One Pro.
# Manual by design: nothing is added to autostart.
#   usage: zram-on.sh [size]      (default 256M)
# Requires /usrdata/kmods/{lzo,zsmalloc,zram}.ko from davnozdu/xreal-zram CI.
set -e
KM=${KM:-/usrdata/kmods}
SIZE=${1:-256M}

for m in lzo zsmalloc zram; do
	grep -q "^$m " /proc/modules || /sbin/insmod "$KM/$m.ko"
done

[ -e /sys/block/zram0 ] || { echo "zram0 did not appear"; exit 1; }

if ! grep -q zram0 /proc/swaps; then
	echo 1 > /sys/block/zram0/reset
	echo "$SIZE" > /sys/block/zram0/disksize
	/sbin/mkswap /dev/zram0 >/dev/null
fi

# zram should take swap traffic first, the eMMC file only as fallback.
# busybox swapon has no -p: the first swapon gets -1, the next one -2, so
# re-add both in order whenever zram is not already the -1 device.
if [ "$(awk '/zram0/{print $5}' /proc/swaps)" != "-1" ]; then
	/sbin/swapoff /dev/zram0 2>/dev/null || true
	/sbin/swapoff /usrdata/swapfile 2>/dev/null || true
	/sbin/swapon /dev/zram0
	[ -e /usrdata/swapfile ] && /sbin/swapon /usrdata/swapfile || true
fi

cat /proc/swaps

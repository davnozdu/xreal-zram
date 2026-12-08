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

# zram should take swap traffic first, the eMMC file only as fallback:
# the first swapon gets priority -1, the next one -2.
if grep -q zram0 /proc/swaps && [ "$(awk '/zram0/{print $5}' /proc/swaps)" != "-1" ]; then
	/sbin/swapoff /dev/zram0 2>/dev/null || true
	/sbin/swapoff /usrdata/swapfile 2>/dev/null || true
	/sbin/swapon /dev/zram0
	[ -e /usrdata/swapfile ] && /sbin/swapon /usrdata/swapfile || true
else
	/sbin/swapon /dev/zram0 2>/dev/null || true
fi

# With zram as primary swap, let the kernel use it aggressively: a page swapped
# out here costs compressed RAM, not eMMC wear.  Leave it at 60 and cold pages
# stay in RAM, which defeats the point of having zram at all.
echo 100 > /proc/sys/vm/swappiness

cat /proc/swaps

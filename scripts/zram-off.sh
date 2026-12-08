#!/bin/sh
# Turn zram swap off and unload the modules (back to the eMMC swapfile only).
/sbin/swapoff /dev/zram0 2>/dev/null || true
/sbin/rmmod zram 2>/dev/null || true
/sbin/rmmod zsmalloc 2>/dev/null || true
/sbin/rmmod lzo 2>/dev/null || true
cat /proc/swaps
free | head -2 | tail -1

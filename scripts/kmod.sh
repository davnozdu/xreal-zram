#!/bin/sh
# kmod.sh - загрузка наших модулей на очках с учётом зависимостей.
#   kmod.sh check            ABI-проверка (abigate.ko грузится и сам отказывается)
#   kmod.sh load <mod>...    загрузить модуль и всё, от чего он зависит
#   kmod.sh unload <mod>...  выгрузить
#   kmod.sh list             что из наших модулей сейчас загружено
# Модули и deps.txt лежат в $KM (по умолчанию /usrdata/kmods).
# Ничего не прописывается в автозагрузку.
KM=${KM:-/usrdata/kmods}

loaded() { grep -q "^$(echo "$1" | tr - _) " /proc/modules; }

# module parameters that the device needs
params() {
	case "$1" in
	# ramoops: the DT region (reserved-memory/ramoops@0x26200000) is not
	# turned into a platform device by 4.9, so pass it explicitly
	ramoops) echo "mem_address=0x26200000 mem_size=0x100000 record_size=0x20000 console_size=0x20000 pmsg_size=0x20000 ecc=0" ;;
	# fixed card index so the loopback never shifts the UAC1 gadget card 0
	snd-aloop) echo "index=7 id=Loopback pcm_substreams=2" ;;
	esac
}

load_one() {
	local m deps d
	m=$1
	loaded "$m" && return 0
	deps=$(awk -v m="$m" '$1==m {print $2}' "$KM/deps.txt" | tr , ' ')
	# crypto the module asks for at run time (request_module; no modprobe on the glasses):
	# cifs needs md4 + arc4 for NTLM and cmac for SMB3 signing, or every login fails (-13)
	case "$m" in cifs) deps="$deps md4 arc4 cmac" ;; esac
	for d in $deps; do load_one "$d" || return 1; done
	[ -f "$KM/$m.ko" ] || { echo "kmod: нет $KM/$m.ko" >&2; return 1; }
	/sbin/insmod "$KM/$m.ko" $(params "$m") || { echo "kmod: insmod $m не удался" >&2; return 1; }
	echo "kmod: $m загружен"
}

case "$1" in
check)
	dmesg -c >/dev/null 2>&1
	/sbin/insmod "$KM/abigate.ko" 2>/dev/null
	r=$(dmesg | grep 'abigate:')
	echo "$r"
	echo "$r" | grep -q 'abigate: PASS' ;;
load)   shift; for m; do load_one "$m" || exit 1; done ;;
unload) shift; for m; do /sbin/rmmod "$m"; done ;;
list)   for f in "$KM"/*.ko; do n=$(basename "$f" .ko); loaded "$n" && echo "$n"; done ;;
*)      sed -n '2,8p' "$0"; exit 2 ;;
esac

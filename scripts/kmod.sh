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

load_one() {
	m=$1
	loaded "$m" && return 0
	deps=$(awk -v m="$m" '$1==m {print $2}' "$KM/deps.txt" | tr , ' ')
	for d in $deps; do load_one "$d" || return 1; done
	[ -f "$KM/$m.ko" ] || { echo "kmod: нет $KM/$m.ko" >&2; return 1; }
	/sbin/insmod "$KM/$m.ko" || { echo "kmod: insmod $m не удался" >&2; return 1; }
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

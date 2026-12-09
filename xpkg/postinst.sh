#!/bin/sh
# postinst пакета kmods (xreal-pkg). Окружение: XPKG_ROOT U OPT ID VERSION OLD_VERSION WORK.
# Модули ядра для XREAL One Pro: tun (USB-туннель), cifs (SMB через ядро), zram, pstore...
# 1) проверка ABI ядра (abigate.ko грузится и сам отказывается): не совпало - загрузчик
#    выключен (/usrdata/kmods/disable), ничего не грузится;
# 2) загрузчик модулей при старте: строка в /etc/init.d/swapfile.sh (единственное изменение
#    вне /usrdata). Защита: если очки упадут во время загрузки модулей, следующая загрузка
#    их выключит.
R=${XPKG_ROOT:-}
K=$U/kmods
say() { echo "kmods-postinst: $*"; }
if [ -z "$R" ]; then
    if KM=$K sh $K/kmod.sh check >/dev/null 2>&1; then
        say "kernel ABI check: PASS"
    else
        touch $K/disable
        say "kernel ABI check FAILED on this firmware: modules stay off ($K/disable)"
        exit 0
    fi
fi
W=$R/etc/init.d/swapfile.sh
LINE='[ -x /usrdata/kmods/kmods-boot.sh ] && /usrdata/kmods/kmods-boot.sh &'
if [ -f "$W" ] && grep -q 'swapfile.sh' "$R/etc/inittab" 2>/dev/null; then
    if ! grep -qF '/usrdata/kmods/kmods-boot.sh' "$W"; then
        [ -f "$OPT/var/swapfile.sh.kmods-orig" ] || { mkdir -p "$OPT/var"; cp "$W" "$OPT/var/swapfile.sh.kmods-orig"; }
        printf '\n# kernel modules (xreal-kmods): loader with an ABI check and a crash guard\n%s\n' "$LINE" >> "$W"
        say "boot loader hook added to /etc/init.d/swapfile.sh"
        touch "$WORK/reboot-required"
    fi
else
    say "no /etc/init.d/swapfile.sh in sysinit: modules load on demand only"
fi
sync
exit 0

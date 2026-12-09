#!/bin/sh
# make.sh VERSION DIST OUT.tar.gz - пакет kmods для xreal-pkg (раскладка от /usrdata).
# DIST = dist/ сборки CI: kmods/*.ko + deps.txt, bin/, scripts/. Отладочные зонды
# (probes/, tlayout.ko) в пакет не входят.
set -eu
VER=$1; D=$(cd "$2" && pwd); OUT=$3
HERE=$(cd "$(dirname "$0")/.." && pwd)
S=$(mktemp -d); P=$S/root
mkdir -p "$P/pkg" "$P/kmods/bin"
echo kmods > "$P/pkg/ID"; echo "$VER" > "$P/pkg/VERSION"
cp "$HERE/xpkg/postinst.sh" "$P/pkg/postinst.sh"; : > "$P/pkg/conffiles"
for f in "$D"/kmods/*.ko; do
    # debug probes stay out: dpattn rebooted the glasses with a Mac; usb3en, u3rst, altvdo, altdev poke the USB PHY
    case "$(basename "$f")" in tlayout.ko|dpattn.ko|usb3en.ko|u3rst.ko|altvdo.ko|altdev.ko) continue ;; esac
    install -m 644 "$f" "$P/kmods/"
done
install -m 644 "$D/kmods/deps.txt" "$D/kmods/build.config" "$P/kmods/"
for b in "$D"/bin/*; do install -m 755 "$b" "$P/kmods/bin/"; done
for f in kmod.sh kmods-boot.sh zram-on.sh zram-off.sh smb-mount.sh wg-up.sh; do
    install -m 755 "$D/scripts/$f" "$P/kmods/$f"
done
chmod 755 "$P/pkg/postinst.sh"
( cd "$P" && tar czf "$OUT" --owner=0 --group=0 pkg kmods )
rm -rf "$S"
tar tzf "$OUT" | wc -l

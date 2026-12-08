#!/bin/sh
# smb-mount.sh - SMB2/3 шара через ядерный cifs.ko (без mount.cifs).
#   smb-mount.sh //192.168.1.10/share /usrdata/mnt/nas user [пароль] [версия]
# Адрес сервера - IP (DNS-апкол ядра без request-key не работает).
# Версия по умолчанию 3.0; для старых NAS - 2.1 или 2.0.
# Пароль можно передать через SMB_PASS, чтобы не светить в ps.
set -e
UNC=$1; MNT=$2; USER=$3; PASS=${4:-$SMB_PASS}; VERS=${5:-3.0}
[ -n "$UNC" ] && [ -n "$MNT" ] || { sed -n '2,6p' "$0"; exit 2; }
D=$(dirname "$0")
"$D/kmod.sh" load cifs
mkdir -p "$MNT"
ip=$(echo "$UNC" | sed 's|^//||; s|/.*||')
opts="vers=$VERS,ip=$ip,iocharset=utf8,uid=0,gid=0,file_mode=0644,dir_mode=0755,cache=loose,rsize=65536,wsize=65536"
if [ -n "$USER" ]; then opts="$opts,username=$USER,password=$PASS"; else opts="$opts,guest"; fi
mount -t cifs "$UNC" "$MNT" -o "$opts"
echo "smb: $UNC -> $MNT ($VERS)"

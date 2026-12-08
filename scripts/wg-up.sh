#!/bin/sh
# wg-up.sh - упрощённый wg-quick для очков (без bash, без policy routing:
# в ядре нет IP_MULTIPLE_TABLES и netfilter).
#   wg-up.sh /usrdata/wg/wg0.conf     поднять
#   wg-up.sh down [wg0]               опустить
# Поддерживаются ключи [Interface]: PrivateKey, Address, DNS, MTU, ListenPort;
# [Peer]: PublicKey, PresharedKey, Endpoint (IP:порт), AllowedIPs, PersistentKeepalive.
# AllowedIPs = 0.0.0.0/0 превращается в 0.0.0.0/1 + 128.0.0.0/1, а до
# Endpoint ставится маршрут через старый шлюз.
set -e
D=$(dirname "$0"); BIN=${BIN:-/usrdata/kmods/bin}; IP="$BIN/ip"; WG="$BIN/wg"
if [ "$1" = down ]; then
	IF=${2:-wg0}; $IP link del "$IF" 2>/dev/null || true
	[ -f "/tmp/$IF.resolv" ] && cat "/tmp/$IF.resolv" > /etc/resolv.conf
	echo "wg: $IF down"; exit 0
fi
CONF=$1; [ -f "$CONF" ] || { sed -n '2,8p' "$0"; exit 2; }
IF=$(basename "$CONF" .conf)
"$D/kmod.sh" load wireguard

val() { sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" "$CONF" | tr ',' ' '; }
ADDR=$(val Address); DNS=$(val DNS); MTU=$(val MTU); EP=$(val Endpoint | head -1)
# конфиг для `wg setconf`: без ключей wg-quick
STRIP=/tmp/$IF.wgconf
grep -viE '^[[:space:]]*(Address|DNS|MTU|Table|PreUp|PostUp|PreDown|PostDown|SaveConfig)[[:space:]]*=' "$CONF" > "$STRIP"
chmod 600 "$STRIP"

$IP link del "$IF" 2>/dev/null || true
$IP link add "$IF" type wireguard
$WG setconf "$IF" "$STRIP"; rm -f "$STRIP"
for a in $ADDR; do $IP address add "$a" dev "$IF"; done
$IP link set "$IF" mtu "${MTU:-1420}" up

GW=$($IP -4 route show default | awk '{print $3; exit}')
for r in $(val AllowedIPs); do
	case "$r" in
	0.0.0.0/0)
		if [ -n "$EP" ] && [ -n "$GW" ]; then $IP route replace "${EP%:*}/32" via "$GW" || true; fi
		$IP route replace 0.0.0.0/1 dev "$IF"; $IP route replace 128.0.0.0/1 dev "$IF" ;;
	::/0) $IP -6 route replace ::/1 dev "$IF" 2>/dev/null || true
	      $IP -6 route replace 8000::/1 dev "$IF" 2>/dev/null || true ;;
	*:*) $IP -6 route replace "$r" dev "$IF" 2>/dev/null || true ;;
	*) $IP route replace "$r" dev "$IF" ;;
	esac
done
if [ -n "$DNS" ]; then
	cp /etc/resolv.conf "/tmp/$IF.resolv" 2>/dev/null || true
	for s in $DNS; do echo "nameserver $s"; done > /etc/resolv.conf 2>/dev/null || echo "wg: /etc/resolv.conf не записать, DNS не изменён"
fi
$WG show "$IF"

#!/bin/sh
# /usr/local/bin/sxmo_bluetoothmenu.sh -- k93: Sxmo's Bluetooth menu without a
# terminal (no command-line windows from menus, 2026-11-30). Comes before
# /usr/bin/sxmo_bluetoothmenu.sh on PATH. Sxmo's own menu runs connect, pair,
# trust and remove as expect scripts in a terminal; here each is one
# bluetoothctl command in the background, and the result is a notification.
#
# Pairing registers a NoInputNoOutput agent for the pairing, so Secure Simple
# Pairing is "just works": confirm on the other device; nothing to type here.
# The BCM4329 is Bluetooth 2.1 (classic only, no BLE): the other device has
# to be discoverable (in its pairing screen) for Scan to find it.
. sxmo_common.sh
. sxmo_hook_icons.sh

CLOSE="$icon_cls Close Menu"
BACK="$icon_arl Back"
SCAN="$icon_fnd Scan for devices"
TURNON="$icon_ton Turn Bluetooth on"
MAP=$(mktemp)
trap 'rm -f "$MAP"' EXIT

bt() { timeout "${T:-15}" bluetoothctl "$@" 2>/dev/null | sed 's/\x1b\[[0-9;]*m//g'; }
notify() { sxmo_notify_user.sh "Bluetooth: $*"; }
powered() { bt show | grep -q 'Powered: yes'; }
field() { printf '%s\n' "$INFO" | sed -n "s/^[[:space:]]*$1: //p" | head -n 1; }

# run a bluetoothctl action, report it: action MAC verb "what it did" [timeout]
action() {
	mac=$1 verb=$2 done=$3
	notify "$NAME: $verb..."
	if T=${4:-20} bt $EXTRA "$verb" "$mac" | grep -q -i -E 'successful|success|changing .* succeeded|device has been removed'; then
		notify "$NAME: $done"
	else
		notify "$NAME: $verb failed"
	fi
	EXTRA=
}

device_menu() {
	mac=$1
	INFO=$(bt info "$mac")
	NAME=$(field Alias); [ -n "$NAME" ] || NAME=$mac
	paired=$(field Paired) trusted=$(field Trusted) connected=$(field Connected)
	pick=$(
		{
			echo "$BACK"
			if [ "$connected" = yes ]; then echo "Disconnect"; else echo "Connect"; fi
			[ "$paired" = yes ] || echo "Pair"
			if [ "$trusted" = yes ]; then echo "Trusted $icon_ton"; else echo "Trusted $icon_tof"; fi
			echo "Remove"
		} | sxmo_dmenu.sh -p "$NAME"
	) || exit 0
	case "$pick" in
		"$BACK"|"") return ;;
		Connect)    action "$mac" connect "connected" 30 ;;
		Disconnect) action "$mac" disconnect "disconnected" ;;
		Pair)       EXTRA="--agent NoInputNoOutput"; action "$mac" pair "paired (confirm on the device if it asks)" 40 ;;
		Trusted*)
			if [ "$trusted" = yes ]; then action "$mac" untrust "not trusted"
			else action "$mac" trust "trusted"; fi ;;
		Remove)     action "$mac" remove "removed" ;;
	esac
}

while :; do
	if ! powered; then
		pick=$(printf '%s\n' "$CLOSE" "$TURNON" | sxmo_dmenu.sh -p "Bluetooth (off)") || exit 0
		case "$pick" in
			"$TURNON") doas sxmo_bluetoothtoggle.sh on >/dev/null 2>&1; sleep 2
				sxmo_hook_statusbar.sh bluetooth >/dev/null 2>&1; continue ;;
			*) exit 0 ;;
		esac
	fi
	: > "$MAP"
	bt devices | while read -r _ mac name; do
		case "$name" in ""|??-??-??-??-??-??) continue ;; esac   # unnamed
		INFO=$(bt info "$mac")
		state=
		if [ "$(field Connected)" = yes ]; then state=" · connected"
		elif [ "$(field Paired)" = yes ]; then state=" · paired"; fi
		printf '%s\t%s\n' "$icon_bth $name$state" "$mac" >> "$MAP"
	done
	pick=$(
		{
			echo "$CLOSE"
			echo "$SCAN"
			cut -f 1 "$MAP"
		} | sxmo_dmenu.sh -p "Bluetooth"
	) || exit 0
	case "$pick" in
		"$CLOSE"|"") exit 0 ;;
		"$SCAN")
			notify "scanning for 12 s (put the other device in pairing mode)"
			T=15 bt --timeout 12 scan on >/dev/null
			continue ;;
	esac
	mac=$(awk -F '\t' -v p="$pick" '$1 == p { print $2; exit }' "$MAP")
	[ -n "$mac" ] && device_menu "$mac"
done

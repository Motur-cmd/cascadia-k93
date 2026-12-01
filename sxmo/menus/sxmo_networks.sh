#!/bin/sh
# /usr/local/bin/sxmo_networks.sh -- k93: the Networks menu, for the k93's
# Wi-Fi (no command-line windows from menus, 2026-11-30). Comes before
# /usr/bin/sxmo_networks.sh on PATH. Sxmo's own menu is NetworkManager
# (nmcli); the k93's Wi-Fi is wpa_supplicant + udhcpc from the boot bundle, so
# this drives that through /usr/local/sbin/k93-wifi (doas). The NFS root on
# usb0 is never touched.
#   Wi-Fi status (connected network and address)
#   Scan & connect: pick a network; a new secured one asks for its password
#     (typed on the on-screen keyboard, hidden); saved ones just join
#   Forget a network
. sxmo_common.sh
. sxmo_hook_icons.sh

CLOSE="$icon_cls Close Menu"
BACK="$icon_arl Back"
SCAN="$icon_fnd Scan & connect"
FORGET="$icon_del Forget a network"
TAB=$(printf '\t')
MAP=$(mktemp)
trap 'rm -f "$MAP"' EXIT

notify() { sxmo_notify_user.sh "Wi-Fi: $*"; }
wifi() { doas /usr/local/sbin/k93-wifi "$@"; }

bars() {   # dBm -> signal bars
	if [ "$1" -ge -55 ]; then echo "▂▄▆█"
	elif [ "$1" -ge -67 ]; then echo "▂▄▆_"
	elif [ "$1" -ge -78 ]; then echo "▂▄__"
	else echo "▂___"; fi
}

# the password: a one-line tofi prompt at the top, input hidden, with the
# on-screen keyboard below it
ask_password() {
	sxmo_keyboard.sh open >/dev/null 2>&1
	pw=$(/usr/local/bin/tofi -c /etc/k93/tofi.conf --require-match=false \
		--hide-input=true --anchor=top --height=110 --num-results=1 \
		--prompt-text "Password for $1: " </dev/null)
	rc=$?
	sxmo_keyboard.sh close >/dev/null 2>&1
	[ $rc = 0 ] || return 1
	printf '%s\n' "$pw"
}

join() {
	ssid=$1 secured=$2 saved=$3
	if [ "$saved" = 1 ] || [ "$secured" = 0 ]; then
		pw=
	else
		pw=$(ask_password "$ssid") || return
		[ -n "$pw" ] || return
	fi
	notify "joining $ssid..."
	res=$(printf '%s\n' "$pw" | wifi connect "$ssid")
	pw=
	notify "$res"
	sxmo_hook_statusbar.sh network >/dev/null 2>&1
}

scan_menu() {
	notify "scanning..."
	wifi scan > "$MAP.scan"
	: > "$MAP"
	while IFS="$TAB" read -r ssid dbm sec saved; do
		label="$(bars "$dbm") $ssid"
		[ "$sec" = 1 ] && label="$label $icon_lck"
		[ "$saved" = 1 ] && label="$label · saved"
		printf '%s\t%s\t%s\t%s\n' "$label" "$ssid" "$sec" "$saved" >> "$MAP"
	done < "$MAP.scan"
	rm -f "$MAP.scan"
	pick=$( { echo "$BACK"; cut -f 1 "$MAP"; } | sxmo_dmenu.sh -p "Networks") || exit 0
	case "$pick" in "$BACK"|"") return ;; esac
	line=$(awk -F '\t' -v p="$pick" '$1 == p { print; exit }' "$MAP")
	[ -n "$line" ] || return
	join "$(printf '%s' "$line" | cut -f 2)" "$(printf '%s' "$line" | cut -f 3)" "$(printf '%s' "$line" | cut -f 4)"
}

forget_menu() {
	pick=$( { echo "$BACK"; wifi saved; } | sxmo_dmenu.sh -p "Forget") || exit 0
	case "$pick" in "$BACK"|"") return ;; esac
	confirm=$(printf '%s\n' "No" "Yes, forget $pick" | sxmo_dmenu.sh -p "Forget $pick?") || return
	case "$confirm" in Yes*) notify "$(wifi forget "$pick")" ;; esac
}

while :; do
	st=$(wifi status)
	case "$st" in
		*"$TAB"*) head="$icon_wif $(printf '%s' "$st" | cut -f 1) · $(printf '%s' "$st" | cut -f 2)" ;;
		*) head="$icon_wif Wi-Fi: ${st:-unknown}" ;;
	esac
	pick=$(printf '%s\n' "$CLOSE" "$head" "$SCAN" "$FORGET" | sxmo_dmenu.sh -p "Networks") || exit 0
	case "$pick" in
		"$CLOSE"|"") exit 0 ;;
		"$SCAN") scan_menu ;;
		"$FORGET") forget_menu ;;
		*) : ;;   # the status line: show it again (refreshed)
	esac
done

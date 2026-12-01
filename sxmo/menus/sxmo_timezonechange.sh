#!/bin/sh
# /usr/local/bin/sxmo_timezonechange.sh -- k93: Sxmo's Change Timezone without
# a terminal (no command-line windows from menus, 2026-11-30). Comes before
# /usr/bin/sxmo_timezonechange.sh on PATH. Pick a region, then a zone, in the
# menu; the zone is set with "doas setup-timezone -z" (alpine-conf) and the
# result is a notification.
#   sxmo_timezonechange.sh          the menu
#   sxmo_timezonechange.sh ZONE     set ZONE (e.g. America/Chicago)
. sxmo_common.sh

Z=/usr/share/zoneinfo
CLOSE="Close Menu"
BACK="Back"

current() { readlink /etc/localtime 2>/dev/null | sed 's#.*/zoneinfo/##'; }

set_zone() {
	if doas setup-timezone -z "$1" >/dev/null 2>&1; then
		sxmo_hook_statusbar.sh time >/dev/null 2>&1
		sxmo_notify_user.sh "Timezone: $1"
	else
		sxmo_notify_user.sh --urgency=critical "Timezone: could not set $1"
		return 1
	fi
}

if [ $# -gt 0 ]; then
	set_zone "$1"
	exit
fi

while :; do
	region=$(
		{
			echo "$CLOSE"
			echo "UTC"
			find "$Z" -mindepth 1 -maxdepth 1 -type d ! -name posix ! -name right \
				! -name Etc ! -name SystemV | sed "s#^$Z/##" | sort
		} | sxmo_dmenu.sh -p "Timezone ($(current))"
	) || exit 0
	case "$region" in
		"$CLOSE"|"") exit 0 ;;
		UTC) set_zone UTC; exit ;;
	esac
	zone=$(
		{
			echo "$BACK"
			find "$Z/$region" -type f | sed "s#^$Z/##" | sort
		} | sxmo_dmenu.sh -p "$region"
	) || exit 0
	case "$zone" in
		"$BACK"|"") continue ;;
	esac
	set_zone "$zone"
	exit
done

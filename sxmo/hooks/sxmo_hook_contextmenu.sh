#!/bin/sh
# configversion: 8ab90a06ea6971affb4f1854b3361e09
# ~k93/.config/sxmo/hooks/apple,k93ap/sxmo_hook_contextmenu.sh -- k93 device
# hook: Sxmo's own context menus (/usr/share/sxmo/default_hooks, called as is),
# kept simple for a touch-only tablet. Entries are matched by the command they
# run, not by label or icon.
#
# No command-line windows from menus (2026-11-30, the user's rule): any entry
# that opens a terminal is dropped -- All Apps (j4 runs terminal apps),
# Help (man), and Config's Upgrade Pkgs, Migrate, Edit configuration, Suspend
# Blockers, Log, Version -- along with the menus that lead to CLIs: Binaries
# (a run prompt), Files (text opens in an editor; "Open in terminal"), Hooks
# (an editor), Scripts (mostly terminal scripts; the rest don't work here).
# Apps stays only while it lists something that is not a terminal app (see
# sxmo_hook_apps.sh here). The one deliberate way in is the **Terminal**
# entry added to the main menu.
#
# No hardware on the k93:
#   Dialer, Texts, Contacts, Modem   no modem (Wi-Fi iPad 2, SXMO_NO_MODEM)
#   Flashlight   no torch LED; Sxmo's check is always true (the status of
#                "brightnessctl | grep | cut" is cut's), then fails
#   Stylus       no stylus
#   Adaptive Brightness   no ambient light sensor
#   Auto-suspend no suspend on the k93 (/sys/power/state is empty)
#   Switch WM    only sway's Sxmo is installed (sxmo_togglewm.sh needs tinydm)
# Lockouts on a device with no keyboard (once off, no touch way back on; a
# stray tap turned Gestures off once):
#   Gestures, Touch
. sxmo_hook_icons.sh

out=$(/usr/share/sxmo/default_hooks/sxmo_hook_contextmenu.sh "$@" | grep -v -E \
	-e 'sxmo_terminal\.sh' \
	-e '\^ (sxmo_brun\.sh|sxmo_files\.sh|sxmo_hookmenu\.sh|sxmo_appmenu\.sh scripts)$' \
	-e '\^ (sxmo_modemdial\.sh|sxmo_modemtext\.sh|sxmo_contactmenu\.sh|sxmo_appmenu\.sh modem)$' \
	-e 'sxmo_flashtoggle\.sh' \
	-e 'inputevent stylus' \
	-e 'sxmo_adaptivebrightness' \
	-e 'sxmo\.nosuspend' \
	-e 'sxmo_power\.sh togglewm' \
	-e "supertoggle_daemon 'sxmo_hook_lisgd'" \
	-e 'inputevent touchscreen')

# the main menu (Sys): Apps only when it has something. Settings (the k93
# Settings app, k93-settings) takes the place of Networks, Bluetooth and
# Config, whose jobs are its pages; then the deliberate Terminal entry.
if [ "$(printf '%s\n' "$out" | head -n 1)" = Sys ]; then
	if [ -z "$(sxmo_hook_apps.sh 2>/dev/null)" ]; then
		out=$(printf '%s\n' "$out" | grep -v -E '\^ sxmo_appmenu\.sh applications$')
	fi
	# Apps brings up the home screen (k93-dash, its apps grid), not Sxmo's text list
	out=$(printf '%s\n' "$out" | sed 's/\^ sxmo_appmenu\.sh applications$/^ k93-dash/')
	out=$(printf '%s\n' "$out" | grep -v -E '\^ (sxmo_networks\.sh|sxmo_bluetoothmenu\.sh)$' |
		awk -v s="$icon_cfg Settings ^ 0 ^ k93-settings" -v t="$icon_trm Terminal ^ 0 ^ sxmo_terminal.sh" '
		/\^ sxmo_appmenu\.sh config$/ { print s; print t; next }
		{ print }')
fi
printf '%s\n' "$out"

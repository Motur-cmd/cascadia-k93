#!/bin/sh
# livetest.sh -- run as k93: take the running sway session's environment
# (PATH, SXMO_*, XDG_*, Wayland, BEMENU_*), open Sxmo's main menu as a
# gesture would, report which menu program came up, then close it.
# Shows that /etc/k93/menu switches the menu without a session restart.
tr '\0' '\n' < "/proc/$(pidof sway)/environ" \
	| grep -E '^(PATH|SXMO_[A-Z_]*|XDG_[A-Z_]*|WAYLAND_DISPLAY|SWAYSOCK|BEMENU_[A-Z]*)=' \
	> /tmp/swayenv
while IFS= read -r v; do export "$v"; done < /tmp/swayenv
echo "session SXMO_MENU=$SXMO_MENU; /etc/k93/menu=$(cat /etc/k93/menu 2>/dev/null); sxmo_dmenu.sh=$(command -v sxmo_dmenu.sh)"
sxmo_appmenu.sh >/dev/null 2>&1 &
sleep 2
echo "menu up: tofi=$(pidof tofi) bemenu=$(pidof bemenu)"
sxmo_dmenu.sh close
sleep 0.5
echo "after close: tofi=$(pidof tofi) bemenu=$(pidof bemenu)"
swaymsg mode default -q

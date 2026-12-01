#!/bin/sh
# /usr/local/bin/k93_home.sh -- the iPad's Home button under Sxmo (run by
# /etc/k93/volkeys on each press, as k93 in the session).  One thing a press:
#   1. a menu open (tofi or bemenu, an overlay, not a window): close it
#   2. a window focused (an app): close it, then home if nothing is left
#      (the keyboard is the home screen's own since 2026-12-01)
#   3. no window: home
# 2026-11-30: tofi is the menu now (/etc/k93/menu); this looked for bemenu
# only.  The menu is killed directly: Sxmo's "sxmo_dmenu.sh close" runs
# pkill "$SXMO_MENU", which with an empty SXMO_MENU kills every process of the
# user.  The sxmo_dmenu.sh wrapper puts sway back in its default mode when
# tofi exits.  Also 2026-11-30: Sxmo shows the keyboard with every terminal,
# and the keyboard used to come first, so a terminal took two presses ("Home
# is not exiting out of the CLIs"); now the window comes first.
# every press leaves a line here (for "Home did nothing" reports)
LOG=/tmp/k93_home.log
log() { echo "$(date +%T) $*" >> "$LOG" 2>/dev/null; }
if P=$(pidof tofi bemenu); then
	log "menu open (pid $P): closing it"
	kill $P
	exit 0
fi
# The home screen (k93-dash, 2026-11-30) lives on its own workspace "home";
# apps open on workspace 1.  Back to it when the current workspace has no
# window left -- but only if it is running, or Home would show an empty screen.
go_home() {
	[ -f "${XDG_RUNTIME_DIR:-/tmp}/k93-dash.pid" ] || return 0
	ws=$(swaymsg -t get_workspaces | jq -r '.[] | select(.focused) | .name')
	[ "$ws" = home ] && return 0
	left=$(swaymsg -t get_tree | jq --arg ws "$ws" '[.. | objects | select(.type? == "workspace" and .name == $ws) | .. | objects | select(.pid? != null)] | length')
	if [ "${left:-0}" -eq 0 ]; then
		log "  workspace $ws empty: home"
		swaymsg -q workspace home
	fi
}
focused=$(swaymsg -t get_tree | jq -r '.. | objects | select(.focused == true) | .type' 2>/dev/null)
app=$(swaymsg -t get_tree | jq -r '.. | objects | select(.focused == true) | .app_id // .name' 2>/dev/null)
log "focused: ${focused:-?} ($app)"
if [ "$app" = k93-dash ]; then
	# already home: never close the home screen; a screen inside it (Jellyfin)
	# goes back to the apps grid (SIGUSR1)
	log "  home screen: back to the apps grid"
	P=$(pidof k93-dash-ui) && kill -USR1 $P
	exit 0
fi
case "$focused" in
	con|floating_con)
		# The polite close first.  Some apps ignore it at times (mpv, pressed
		# while it was in front, 2026-11-30: the request went out, the window
		# stayed), so if that app's window is still there a second later,
		# terminate the app -- Home has to work.
		pid=$(swaymsg -t get_tree | jq -r '.. | objects | select(.focused == true) | .pid // empty' 2>/dev/null)
		app=$(swaymsg -t get_tree | jq -r '.. | objects | select(.focused == true) | .app_id // .name' 2>/dev/null)
		con=$(swaymsg -t get_tree | jq -r '.. | objects | select(.focused == true) | .id' 2>/dev/null)
		# The last window on its workspace: home FIRST, then close it -- closed
		# first, the empty workspace (the old desktop) showed until home came
		# up (2026-11-30).  Closed by id, since focus has moved on by then.
		ws=$(swaymsg -t get_workspaces | jq -r '.[] | select(.focused) | .name')
		left=$(swaymsg -t get_tree | jq --arg ws "$ws" '[.. | objects | select(.type? == "workspace" and .name == $ws) | .. | objects | select(.pid? != null)] | length')
		if [ "${left:-0}" -le 1 ] && [ "$ws" != home ] && [ -f "${XDG_RUNTIME_DIR:-/tmp}/k93-dash.pid" ]; then
			log "  last window on $ws: home first"
			swaymsg -q workspace home
		fi
		swaymsg "[con_id=$con] kill" >/dev/null
		if [ -n "$pid" ]; then
			n=0
			while [ $n -lt 10 ] && swaymsg -t get_tree | jq -e ".. | objects | select(.pid? == $pid)" >/dev/null 2>&1; do
				sleep 0.1; n=$((n + 1))
			done
			if swaymsg -t get_tree | jq -e ".. | objects | select(.pid? == $pid)" >/dev/null 2>&1; then
				log "  $app (pid $pid) ignored the close: terminating it"
				kill -TERM "$pid" 2>/dev/null
			else
				log "  $app closed"
			fi
		fi
		# the window takes a moment to leave the tree; then home if nothing
		# is left here
		sleep 0.3
		go_home
		;;
	*)
		# no window in front: home
		go_home
		;;
esac
exit 0

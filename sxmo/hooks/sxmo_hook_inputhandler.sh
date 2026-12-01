#!/bin/sh
# configversion: 113bf453dd3310afff192d841089e5ac
# ~k93/.config/sxmo/hooks/sxmo_hook_inputhandler.sh -- Sxmo's input handler,
# changed for the k93 (2026-11-29):
#
# * The volume buttons change the volume, nothing else.  Sxmo's default makes
#   them menu keys (open the app menu, move through a menu), which with slow
#   CPU drawing also stacked menus up.  Now each press is 3 dB on whichever
#   output is live: "Headphone Playback Volume" with the jack in, else
#   "Speaker Playback Volume" (cs42l63, card 0).  Menus are touch-only (Home
#   closes one).
# * Swipes don't queue up: one is dropped while a menu (tofi or bemenu) is open, or
#   while another swipe's action is still running (and for half a second
#   after it).  lisgd starts one handler per swipe in the background, so a
#   burst of swipes used to become a queue of menus.
# * The power button is Sxmo's own.
STEP=3dB
case "$1" in
	volup_*|voldown_*)
		if amixer -c 0 cget iface=CARD,name='Headphone Jack' 2>/dev/null | grep -q 'values=on'; then
			ctl=Headphone
		else
			ctl=Speaker
		fi
		case "$1" in volup_*) d=+ ;; *) d=- ;; esac
		amixer -q -c 0 sset "$ctl" "$STEP$d"
		exit 0
		;;
	*powerbutton*)
		exec /usr/share/sxmo/default_hooks/sxmo_hook_inputhandler.sh "$@"
		;;
esac
pidof tofi bemenu >/dev/null 2>&1 && exit 0
exec 9>"${XDG_RUNTIME_DIR:-/tmp}/sxmo_gesture.lock"
flock -n 9 || exit 0
/usr/share/sxmo/default_hooks/sxmo_hook_inputhandler.sh "$@"
sleep 0.5

#!/bin/sh
# /usr/local/bin/sxmo_dmenu.sh -- k93: Sxmo's menu wrapper with a tofi case.
# Comes before /usr/bin/sxmo_dmenu.sh on PATH. The menu is /etc/k93/menu's
# first word when that file exists (read on every call, so changing it takes
# effect at once, no session restart), else $SXMO_MENU. With tofi, menus are
# drawn by the k93-patched tofi (/usr/local/bin/tofi: tap to pick, swipe to
# page) with /etc/k93/tofi.conf; anything else goes to Sxmo's own script
# unchanged.
#
# Sxmo passes -p PROMPT, -i, and now and then -I/--index N, -l N, -H N, -L N.
# tofi is case-insensitive already (-i), has no initial-selection option
# (-I/--index are dropped) and lists as many rows as fit (-l becomes
# --num-results only when asked).
if [ -r /etc/k93/menu ]; then
	read -r m _ </etc/k93/menu && [ -n "$m" ] && SXMO_MENU=$m && export SXMO_MENU
fi
[ "$SXMO_MENU" = tofi ] || exec /usr/bin/sxmo_dmenu.sh "$@"

. sxmo_common.sh

case "$1" in
	--show-over-lockscreen) shift ;;
	isopen) exec pidof tofi >/dev/null ;;
	close) pidof tofi >/dev/null && exec kill $(pidof tofi); exit 0 ;;
esac

cleanmode() { :; }
if [ -n "$WAYLAND_DISPLAY" ] && [ "$SXMO_WM" = sway ] \
		&& sxmo_state.sh get | grep -q unlock; then
	swaymsg mode menu -q # disable default button inputs
	cleanmode() { swaymsg mode default -q; }
	trap 'cleanmode' TERM INT
fi

prompt=
nres=
while [ $# -gt 0 ]; do
	case "$1" in
		-p) prompt=$2; shift ;;
		-l) nres=$2; shift ;;
		-I|--index|-H|-L) shift ;;
		-i) ;;
		*) ;;
	esac
	shift
done

set -- -c /etc/k93/tofi.conf
[ -n "$prompt" ] && set -- "$@" --prompt-text "$prompt"
[ -z "$prompt" ] && set -- "$@" --prompt-text ""
[ -n "$nres" ] && set -- "$@" --num-results "$nres"

/usr/local/bin/tofi "$@"
returned=$?
cleanmode
exit "$returned"

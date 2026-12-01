#!/bin/sh
# /usr/local/bin/sxmo_brun.sh -- k93: Sxmo's "Binaries" (run a command) with a
# tofi case. Comes before /usr/bin/sxmo_brun.sh on PATH. Sxmo's own script
# knows only dmenu, bemenu and wofi, so with tofi it did nothing. The menu is
# /etc/k93/menu's first word when that file exists (as in sxmo_dmenu.sh),
# else $SXMO_MENU.
if [ -r /etc/k93/menu ]; then
	read -r m _ </etc/k93/menu && [ -n "$m" ] && SXMO_MENU=$m && export SXMO_MENU
fi
[ "$SXMO_MENU" = tofi ] || exec /usr/bin/sxmo_brun.sh "$@"

# tofi-run lists the binaries on PATH and prints the pick; run it like
# Sxmo's dmenu case does
cmd=$(/usr/local/bin/tofi-run -c /etc/k93/tofi.conf --prompt-text "Run: " \
	--require-match=false) || exit 1
[ -n "$cmd" ] || exit 1
printf '%s\n' "$cmd" | exec setsid -f "${SHELL:-/bin/sh}"

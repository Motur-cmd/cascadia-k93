#!/bin/sh
# k93-trim-session.sh -- (root, on the iPad, once) take out what the home
# screen (k93-dash) replaced from Sxmo's session.  2026-12-01.
#
#   * the top bar (swaybar): the home screen's header shows all of it
#   * touch gestures (lisgd): the home screen is the menu
#   * the side-switch keyboard script (k93_kbswitch.sh): the home screen has
#     its own keyboard; the switch is rotation lock now (/etc/k93/volkeys)
#
# Live, and for the next boot; every file it changes is backed up first
# (*.before-trim).  Sxmo's own files are not touched.  Run again: no change.
set -u
U=k93
H=/home/$U
C=$H/.config/sxmo/sway
UID_=$(id -u $U)
export XDG_RUNTIME_DIR=/run/user/$UID_
SOCK=$(ls $XDG_RUNTIME_DIR/sway-ipc.*.sock 2>/dev/null | head -n 1)
as_user() { su $U -s /bin/sh -c "env XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR SWAYSOCK=$SOCK PATH=/usr/local/bin:/usr/bin:/bin $1"; }

[ -f $C.before-trim ] || cp -p $C $C.before-trim

# 1. the bar: its block commented out (the config), the bar stopped (live)
awk '
	/^bar \{/ && !done { inbar = 1; print "# k93: no top bar -- the home screen header shows it all (2026-12-01)" }
	inbar { print "# " $0; if ($0 ~ /^\}/) { inbar = 0; done = 1 }; next }
	{ print }' $C > $C.new && mv $C.new $C
chown $U:$U $C
[ -n "$SOCK" ] && as_user "swaymsg -q bar bar-0 mode invisible" 2>/dev/null
pkill -x swaybar 2>/dev/null && echo "top bar stopped"

# 2. gestures: Sxmo's start hook skips lisgd when this file exists
mkdir -p $H/.cache/sxmo && touch $H/.cache/sxmo/sxmo.nogesture && chown -R $U:$U $H/.cache/sxmo
as_user "superctl stop sxmo_hook_lisgd" >/dev/null 2>&1 && echo "gestures stopped"

# 3. the side-switch keyboard script: out of the config, stopped, removed
sed -i 's|^exec k93_kbswitch.sh$|# exec k93_kbswitch.sh  -- retired 2026-12-01: the switch is rotation lock (volkeys)|' $C
for p in /proc/[0-9]*; do
	{ tr '\0' ' ' < $p/cmdline; } 2>/dev/null | grep -q '^/bin/sh /usr/local/bin/k93_kbswitch.sh' || continue
	pid=${p#/proc/}
	pkill -P "$pid" 2>/dev/null # its evtest and sleep loop -- not volkeys' evtest
	kill "$pid" 2>/dev/null
done
rm -f /usr/local/bin/k93_kbswitch.sh $XDG_RUNTIME_DIR/k93_kbswitch $XDG_RUNTIME_DIR/k93_kbswitch.lock
as_user "sxmo_keyboard.sh close" >/dev/null 2>&1

echo "== sway config now:"
grep -n -E "^# k93: no top bar|^# exec k93_kbswitch|^exec |^for_window \[app_id=\"k93-dash" $C

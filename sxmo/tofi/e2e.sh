#!/bin/sh
export PATH=/usr/local/bin:$PATH
export XDG_RUNTIME_DIR=/run/user/$(id -u)
export WAYLAND_DISPLAY=wayland-1
export SWAYSOCK=$(ls $XDG_RUNTIME_DIR/sway-ipc.* | head -1)
. /etc/profile.d/sxmo_init.sh >/dev/null 2>&1
export SXMO_WM=sway BEMENU_BACKEND=wayland
ff() { [ -n "$(awk -f /tmp/firstframe.awk "$1" 2>/dev/null)" ]; }
run() { # label, then the command
	label=$1; shift
	rm -f /tmp/e2e.err
	s=$(date +%s%N)
	"$@" >/dev/null 2>/tmp/e2e.err &
	n=0; while ! ff /tmp/e2e.err && [ $n -lt 1500 ]; do sleep 0.005; n=$((n+1)); done
	e=$(date +%s%N)
	echo "$label: $(( (e-s)/1000000 )) ms"
	sleep 0.3
	kill $(pidof tofi) $(pidof bemenu) 2>/dev/null
	wait; swaymsg mode default -q; sleep 0.5
}
items() { seq 1 30 | sed 's/^/item /'; }
bare_bemenu() { items | bemenu -l 16; }
bare_tofi() { items | tofi -c /etc/k93/tofi.conf; }
for i in 1 2 3; do
	WAYLAND_DEBUG=1 run "bare bemenu      " bare_bemenu
	WAYLAND_DEBUG=1 run "bare tofi        " bare_tofi
done
for i in 1 2 3; do
	SXMO_MENU=bemenu WAYLAND_DEBUG=1 run "main menu, bemenu" sxmo_appmenu.sh
	SXMO_MENU=tofi WAYLAND_DEBUG=1 run "main menu, tofi  " sxmo_appmenu.sh
done

#!/bin/sh
# menutry.sh [PICK_1=... PICK_2=...] -- COMMAND...   (run as k93)
# runs COMMAND in the live sway session's environment with the stub menu
tr '\0' '\n' < "/proc/$(pidof sway)/environ" | grep -E '^(PATH|SXMO_[A-Z_]*|XDG_[A-Z_]*|WAYLAND_DISPLAY|BEMENU_[A-Z]*|DBUS_SESSION_BUS_ADDRESS)=' > /tmp/swayenv
while IFS= read -r v; do export "$v"; done < /tmp/swayenv
export SWAYSOCK=$(ls $XDG_RUNTIME_DIR/sway-ipc.*.sock | head -1)
[ -n "$DBUS_SESSION_BUS_ADDRESS" ] || export DBUS_SESSION_BUS_ADDRESS=$(cat $XDG_RUNTIME_DIR/dbus.bus 2>/dev/null)
mkdir -p /tmp/stubbin; cp /tmp/k93menu/stub_dmenu.sh /tmp/stubbin/sxmo_dmenu.sh; chmod 755 /tmp/stubbin/sxmo_dmenu.sh
export PATH=/tmp/stubbin:$PATH
while [ $# -gt 0 ] && [ "$1" != -- ]; do export "$1"; shift; done; shift
rm -f /tmp/stub.log /tmp/stub.n
timeout 25 "$@" >/tmp/try.out 2>/tmp/try.err; rc=$?
swaymsg mode default -q 2>/dev/null
echo "rc=$rc"; cat /tmp/stub.log 2>/dev/null
[ -s /tmp/try.out ] && { echo "-- stdout"; tail -5 /tmp/try.out; }
[ -s /tmp/try.err ] && { echo "-- stderr"; grep -v -E "jq: error|^$" /tmp/try.err | tail -8; }

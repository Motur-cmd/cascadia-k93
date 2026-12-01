#!/bin/sh
# run as root: tofi as k93; optional: screenshot, gesture; print what tofi chose
# usage: tofitest.sh shot | tap X Y | swipe X0 Y0 X1 Y1 [then tap X Y]
U=$(id -u k93)
ENVS="${WD:+WAYLAND_DEBUG=1 }XDG_RUNTIME_DIR=/run/user/$U WAYLAND_DISPLAY=wayland-1"
OPTS="--width=100% --height=100% --font-size=28 --result-spacing=24 --padding-left=40 --padding-top=30 --outline-width=0 --border-width=0"
rm -f /tmp/tofi.out /tmp/tofi.err
su k93 -c "seq 1 60 | sed 's/^/item /' | env $ENVS /usr/local/bin/tofi $OPTS >/tmp/tofi.out 2>/tmp/tofi.err" &
sleep 1.5
case "$1" in
shot) su k93 -c "env $ENVS grim /tmp/tofi.png"; ls -la /tmp/tofi.png; kill $(pidof tofi) ;;
tap) /usr/local/bin/evgest /dev/input/event1 "$2" "$3" ;;
swipe) /usr/local/bin/evgest /dev/input/event1 "$2" "$3" "$4" "$5"; sleep 0.5
       [ -n "$6" ] && { su k93 -c "env $ENVS grim /tmp/tofi.png"; /usr/local/bin/evgest /dev/input/event1 "$6" "$7"; } ;;
esac
sleep 1
pidof tofi >/dev/null && { echo "tofi still open"; kill $(pidof tofi); }
wait
echo "chose: [$(cat /tmp/tofi.out)]"; cat /tmp/tofi.err

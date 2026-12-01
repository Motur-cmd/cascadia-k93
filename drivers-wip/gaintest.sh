#!/bin/sh
# gaintest.sh REG VAL... -- for each value: play a 1 kHz tone from the speaker,
# record 2 s from the mic meanwhile, set REG=VAL just after the capture's own
# prepare, print the level.  ON THE DEVICE.
REG=$1; shift
for v in "$@"; do
	/usr/local/bin/sinegen 44100 3.5 1000 3000 | aplay -q -D hw:0,0 -f S16_LE -c 2 -r 44100 &
	sleep 0.3
	arecord -q -D hw:0,0 -f S16_LE -c 2 -r 44100 -d 2 -t raw /tmp/g.raw &
	sleep 0.25
	[ "$v" != base ] && i2cset -f -y 0 0x4a $REG $v
	wait
	echo "$REG=$v: $(/usr/local/bin/recstat /tmp/g.raw | cut -d';' -f1)"
	sleep 0.3
done

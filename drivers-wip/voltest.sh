#!/bin/sh
# voltest.sh REG_A REG_B V1 V2 V3 V4 -- a 17 s 440 Hz tone; 4 s at each value
# written to both registers (after the driver's own prepare).  ON THE DEVICE.
A=$1; B=$2; shift 2
sinegen 44100 17 440 | aplay -q -D hw:0,0 -f S16_LE -c 2 -r 44100 &
sleep 0.6
for v in "$@"; do
	i2cset -f -y 0 0x4a $A $v; i2cset -f -y 0 0x4a $B $v
	echo "$(date +%S) $A/$B = $v"
	sleep 4
done
wait

#!/bin/sh
# swtest.sh -- for each TS3A8235 reg 2 value: set it, read codec 0x70-0x7a and
# the switch, play 4 s through iOS's headphone codec values.  ON THE DEVICE.
n=1
for a in 0x42 0x43 0x46; do
	i2cset -f -y 0 0x3b 0x02 $a
	sleep 0.3
	echo "== tone $n: switch reg2=$a; switch $(i2cdump -f -y -r 0-4 0 0x3b b | tail -1 | cut -c5-19); codec70 $(i2cdump -f -y -r 0x70-0x7a 0 0x4a b | tail -1 | cut -c5-37)"
	sed -i 's/sinegen 44100 6 440/sinegen 44100 4 440/' /tmp/hptest.sh
	/tmp/hptest.sh >/dev/null
	n=$((n+1)); sleep 2
done

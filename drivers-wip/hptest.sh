#!/bin/sh
# hptest.sh -- 6 s tone; after the driver's speaker prepare, switch the codec to
# iOS's headphone values (debug/audio/ios-codec-headphones.txt) and mute the
# speaker (GPIO 39 low).  ON THE DEVICE.
/usr/local/bin/sinegen 44100 6 440 | aplay -q -D hw:0,0 -f S16_LE -c 2 -r 44100 &
sleep 0.6
peek w 0x3fa0009c 0x202 >/dev/null 2>&1
for rv in 1d:00 1f:19 20:19 21:40 22:40 23:65 3b:00 3d:00 41:40 45:80 49:bf 07:3b; do
	i2cset -f -y 0 0x4a 0x${rv%:*} 0x${rv#*:}
done
echo "HP values written"
wait

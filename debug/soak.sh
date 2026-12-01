#!/bin/sh
# k93 Wi-Fi soak test, runs ON THE DEVICE, detached.
# soak.sh <server-ip> <port> <sha256-prefix> [minutes]
# Logs to /tmp/wt/soak.log; touches /tmp/wt/soak.done at the end.
SRV=$1; PORT=$2; SHA=$3; MIN=${4:-30}
L=/tmp/wt/soak.log
GW=$(ip route | sed -n 's/^default via \([0-9.]*\) dev wlan0.*/\1/p' | head -1)
end=$(( $(cut -d. -f1 /proc/uptime) + MIN * 60 ))
echo "soak start uptime=$(cut -d. -f1 /proc/uptime) for ${MIN} min" > $L
# continuous gateway ping, 1/s, in the background
ping -i 1 -W 2 -I wlan0 "$GW" > /tmp/wt/soak-ping.txt 2>&1 &
PP=$!
n=0; ok=0; bad=0; fail=0
while [ $(cut -d. -f1 /proc/uptime) -lt $end ]; do
	n=$((n + 1))
	t0=$(cut -d' ' -f1 /proc/uptime)
	if wget -q -T 30 -O /tmp/wt/soak.blob "http://$SRV:$PORT/blob"; then
		t1=$(cut -d' ' -f1 /proc/uptime)
		h=$(sha256sum /tmp/wt/soak.blob | cut -c1-16)
		if [ "$h" = "$SHA" ]; then ok=$((ok + 1)); r=ok; else bad=$((bad + 1)); r=BADSUM; fi
		echo "dl $n $r ${t0}->${t1}" >> $L
	else
		fail=$((fail + 1)); echo "dl $n FAILED at $t0" >> $L
	fi
	rm -f /tmp/wt/soak.blob
	for m in 1 2; do
		sleep 60
		rx=$(grep -c 'bytes from' /tmp/wt/soak-ping.txt)
		echo "t=$(cut -d. -f1 /proc/uptime) link=$(iw dev wlan0 link | grep -c Connected) ping_rx=$rx hdrerr=$(dmesg | grep -c 'HW header checksum error') crcerr=$(dmesg | grep -c 's5ltr ERROR') rxfail=$(dmesg | grep -c rxfail)" >> $L
		[ $(cut -d. -f1 /proc/uptime) -ge $end ] && break
	done
done
kill $PP 2>/dev/null; sleep 1
echo "downloads: $n total, $ok ok, $bad bad checksum, $fail failed" >> $L
echo "gateway ping: $(grep -m1 'packets transmitted' /tmp/wt/soak-ping.txt)" >> $L
echo "soak end uptime=$(cut -d. -f1 /proc/uptime)" >> $L
touch /tmp/wt/soak.done

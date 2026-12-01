#!/bin/sh
# k93-clk-test.sh "PARAMS" -- reload brcmfmac with PARAMS (e.g. the clock
# workarounds off: "k93_force_alp=0 k93_no_reload=0 k93_skip_clkavail=0"),
# join Wi-Fi with the boot's remembered network, and run traffic.
# Module: ~/brcmfmac-clean2.ko (clean + k93_skip_clkavail parameter).
D=root@10.55.0.2
P=${1:-}
MOD=${MOD:-$HOME/brcmfmac-clean2.ko}
SRV=192.168.1.217; PORT=8099
OUT=~/k93-clk-$(date +%m%d-%H%M%S).txt
SD=$(mktemp -d); head -c 4194304 /dev/urandom > $SD/blob
SHA=$(sha256sum $SD/blob | cut -c1-16)
( cd $SD && exec timeout 600 python3 -m http.server $PORT --bind $SRV > /dev/null 2>&1 ) &
SPID=$!
sleep 2
ssh $D 'cat > /tmp/brcmfmac-clean2.ko' < "$MOD"
echo "params: ${P:-(defaults)}" | tee $OUT
ssh $D "
	/usr/bin/wifi down >/dev/null 2>&1
	for try in 1 2 3; do
		modprobe -r brcmfmac_wcc brcmfmac 2>/dev/null; sleep 1
		modprobe brcmutil
		dmesg | wc -l > /tmp/clk.mark
		insmod /tmp/brcmfmac-clean2.ko feature_disable=0x2000 $P
		i=0; while [ ! -e /sys/class/net/wlan0 ] && [ \$i -lt 20 ]; do i=\$((i+1)); sleep 1; done
		if [ -e /sys/class/net/wlan0 ]; then echo \"load: wlan0 after ~\$i s (try \$try)\"; break; fi
		echo \"load try \$try: no wlan0 -- \$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -E 'corrupt|failed|error' | head -2 | cut -c16-110 | tr '\n' ' ')\"
	done
	[ -e /sys/class/net/wlan0 ] || exit 1
	echo \"dmesg: \$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -cE 'k93w csr write') forced-ALP CSR rewrites, \$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -c 'skipping pmucontrol') RES_RELOAD skips, \$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -c 'skipping CLK_AVAIL') CLK_AVAIL skips, verified=\$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -c 'downloaded and verified')\"
	e0=\$(dmesg | grep -c 'HW header checksum error')
	/usr/bin/wifi up 2>&1 | sed 's/\"[^\"]*\"/\"..\"/g; s/[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}/x.x.x.x/g' | tail -1
	ok=0
	for n in 1 2 3; do
		if wget -q -T 30 -O /tmp/clk.blob http://$SRV:$PORT/blob && [ \"\$(sha256sum /tmp/clk.blob | cut -c1-16)\" = $SHA ]; then ok=\$((ok+1)); fi
		rm -f /tmp/clk.blob
	done
	GW=\$(ip route | sed -n 's/^default via \([0-9.]*\) dev wlan0.*/\1/p' | head -1)
	ping -c 60 -i 0.2 -W 2 -I wlan0 \"\$GW\" > /tmp/clk.ping 2>&1
	echo \"traffic: \$ok/3 downloads ok; ping: \$(grep -m1 'packets transmitted' /tmp/clk.ping)\"
	echo \"F2 header checksum errors during traffic: \$((\$(dmesg | grep -c 'HW header checksum error') - e0))\"
	echo \"backplane errors since load: \$(dmesg | tail -n +\$(cat /tmp/clk.mark) | grep -cE 'brcmf_sdio(d)?_.*(error|failed)|s5ltr ERROR')\"
" 2>&1 | tee -a $OUT
kill $SPID 2>/dev/null; rm -rf "$SD"
echo "saved $OUT"

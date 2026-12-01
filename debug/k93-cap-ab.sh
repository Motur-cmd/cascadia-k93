#!/bin/sh
# k93-cap-ab.sh -- does the trace driver's max_blk=1 cap bring the read lag?
# Needs the TRACE6 bundle booted.  For mode A (uncapped) and B (max_blk=1):
#   1. raw read probe: k93w32 (k93_seq=1) -- W/r/X/Y sequence, counts BAD reads
#   2. real use: clean brcmfmac from the image, `wifi up`, 3 x 4 MiB HTTP
#      downloads from raphael (sha256-checked) + 60 gateway pings; counts F2
#      header checksum errors.
# Result: ~/k93-cap-ab-MMDD-HHMM.txt; summary on stdout.
D=root@10.55.0.2
SRV=192.168.1.217; PORT=8099
PROBE=$HOME/brcmfmac-k93w32.ko
OUT=~/k93-cap-ab-$(date +%m%d-%H%M).txt
ssh $D 'test -e /sys/module/sdhci_s5l8940x/parameters/max_blk' \
	|| { echo "not a TRACE kernel (no max_blk parameter)"; exit 1; }

# file server for the downloads (stopped by PID at the end)
SD=$(mktemp -d); head -c 4194304 /dev/urandom > $SD/blob
SHA=$(sha256sum $SD/blob | cut -c1-16)
( cd $SD && exec timeout 1200 python3 -m http.server $PORT --bind $SRV > /dev/null 2>&1 ) &
SPID=$!
sleep 2
ssh $D 'cat > /tmp/brcmfmac-k93w32.ko' < "$PROBE"

reload_clean() {	# clean brcmfmac from the image; two tries (reload artifact)
	ssh $D '
		/usr/bin/wifi down >/dev/null 2>&1
		for try in 1 2 3; do
			modprobe -r brcmfmac_wcc brcmfmac 2>/dev/null; sleep 1
			modprobe brcmfmac
			i=0; while [ ! -e /sys/class/net/wlan0 ] && [ $i -lt 20 ]; do i=$((i+1)); sleep 1; done
			[ -e /sys/class/net/wlan0 ] && { echo "clean brcmfmac up (try $try)"; exit 0; }
		done
		echo "clean brcmfmac: no wlan0 after 3 tries"; exit 1'
}

for MODE in A B; do
	MB=0; [ $MODE = B ] && MB=1
	echo "===== mode $MODE: max_blk=$MB =====" | tee -a $OUT
	# 1. raw probe
	ssh $D "
		/usr/bin/wifi down >/dev/null 2>&1
		modprobe -r brcmfmac_wcc brcmfmac 2>/dev/null; sleep 1
		echo $MB > /sys/module/sdhci_s5l8940x/parameters/max_blk
		modprobe brcmutil
		dmesg | wc -l > /tmp/ab.mark
		insmod /tmp/brcmfmac-k93w32.ko k93_seq=1
		sleep 12
		dmesg | tail -n +\$(cat /tmp/ab.mark)
		rmmod brcmfmac 2>/dev/null" > /tmp/ab-probe.txt 2>&1
	cat /tmp/ab-probe.txt >> $OUT
	nseq=$(grep -cE 'k93w seq +[0-9]+ r ' /tmp/ab-probe.txt)
	nbad=$(grep -E 'k93w seq +[0-9]+ r ' /tmp/ab-probe.txt | grep -c BAD)
	echo "probe: $nbad of $nseq raw reads BAD ($(grep -E 'k93w seq +[0-9]+ r ' /tmp/ab-probe.txt | grep BAD | sed -E 's/.*seq +([0-9]+) .*/\1/' | tr '\n' ' '))" | tee -a $OUT
	grep -m1 -E 'max_blk_count now' /tmp/ab-probe.txt | cut -c16- | tee -a $OUT
	# 2. real use
	reload_clean | tee -a $OUT
	ssh $D "
		e0=\$(dmesg | grep -c 'HW header checksum error')
		/usr/bin/wifi up 2>&1 | sed 's/\"[^\"]*\"/\"..\"/g; s/[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}/x.x.x.x/g' | tail -1
		ok=0
		for n in 1 2 3; do
			if wget -q -T 30 -O /tmp/ab.blob http://$SRV:$PORT/blob && [ \"\$(sha256sum /tmp/ab.blob | cut -c1-16)\" = $SHA ]; then ok=\$((ok+1)); fi
			rm -f /tmp/ab.blob
		done
		GW=\$(ip route | sed -n 's/^default via \([0-9.]*\) dev wlan0.*/\1/p' | head -1)
		ping -c 60 -i 0.2 -W 2 -I wlan0 \"\$GW\" > /tmp/ab.ping 2>&1
		echo \"traffic: \$ok/3 downloads ok; ping: \$(grep -m1 'packets transmitted' /tmp/ab.ping)\"
		echo \"F2 header checksum errors during traffic: \$((\$(dmesg | grep -c 'HW header checksum error') - e0))\"
		echo \"max_blk_count now: \$(cat /sys/module/sdhci_s5l8940x/parameters/max_blk)\"" 2>&1 | tee -a $OUT
done

# leave the device as booted: uncapped, clean driver, joined
ssh $D 'echo 0 > /sys/module/sdhci_s5l8940x/parameters/max_blk' 2>/dev/null
reload_clean > /dev/null 2>&1; ssh $D '/usr/bin/wifi up > /dev/null 2>&1' 2>/dev/null
kill $SPID 2>/dev/null; rm -rf "$SD" /tmp/ab-probe.txt
echo "saved $OUT"

#!/bin/sh
# k93-trace6-run.sh -- read-lag root-cause capture.  Needs the TRACE6 bundle
# booted (raphael: ~/cascadia/repo/output/trace6/, staged by hand).
# Replaces the boot-time brcmfmac with the k93w22 probe module, which runs
# the raw read sequence (k93_seq=1: W W r r X r r r K r ...; X = SDHCI DAT
# reset, the step that turns the lag on), and has the trace6 host driver
# dump every data command's interrupt / data-port-read record meanwhile.
# Result: ~/k93-trace6-MMDD-HHMM.txt (k93w seq lines + s5ltr TRACE dumps).
D=root@10.55.0.2
MOD=${1:-$HOME/brcmfmac-k93w22.ko}
ssh $D 'test -e /sys/module/sdhci_s5l8940x/parameters/dump_data' \
	|| { echo "not a TRACE6 kernel (no dump_data parameter)"; exit 1; }
ssh $D 'cat > /tmp/brcmfmac-k93w22.ko' < "$MOD"
OUT=~/k93-trace6-$(date +%m%d-%H%M).txt
ssh $D '
	killall wpa_supplicant udhcpc 2>/dev/null
	ip link set wlan0 down 2>/dev/null
	modprobe -r brcmfmac_wcc brcmfmac 2>/dev/null
	sleep 1
	dmesg | wc -l > /tmp/trace6.mark
	echo 1500 > /sys/module/sdhci_s5l8940x/parameters/dump_data
	modprobe brcmutil
	insmod /tmp/brcmfmac-k93w22.ko k93_seq=1
	sleep 15
	echo 0 > /sys/module/sdhci_s5l8940x/parameters/dump_data
	dmesg | tail -n +$(cat /tmp/trace6.mark)
' > $OUT 2>&1
echo "saved $OUT ($(wc -l < $OUT) lines)"
echo "seq results:"
grep -E "k93w seq +[0-9]+ [rWXKC] " $OUT | sed -E 's/ +present .*//' | cut -c16- | head -30
echo "TRACE dumps: $(grep -c 's5ltr TRACE' $OUT)"

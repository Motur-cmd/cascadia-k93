#!/bin/sh
# k93 Wi-Fi test on the TRACE kernel (brcmfmac built as a module).
# Usage on raphael:  ~/wifi-test2.sh [max_blk] [pio_delay]
#   max_blk   1 = one block per CMD53 (default), 0 = host default (multi-block)
# The test runs ON THE DEVICE, detached: Ctrl-C here does not stop it, and
# running this again just re-fetches the result.  It refuses to load the
# driver twice in one boot (only the first load is a clean test).
#
# - loads brcmutil, brcmfmac (FWSUP off: wpa_supplicant does the 4-way
#   handshake on the host) and the 6.12 vendor module brcmfmac-wcc;
# - appends a test macaddr to the DEVICE copy of the NVRAM (the Apple
#   firmware gets its MAC from the host);
# - brings wlan0 up and scans (only BSS counts are logged);
# - if ~/.k93-wifi.conf exists on raphael (a wpa_supplicant config, mode
#   600, kept out of the repo), connects with it, runs DHCP and pings the
#   gateway.  The config goes to /tmp on the device (RAM) and is never
#   printed; network names, addresses and BSSIDs are not logged.
MB=${1:-1}; PD=${2:-0}
MAC=${K93_WLAN_MAC:-02:10:5a:05:00:10}	# locally administered test MAC
WIFICONF=${K93_WIFI_CONF:-$HOME/.k93-wifi.conf}
D=root@10.55.0.2
# wait for the device sshd (the link answers ping before dropbear is up)
i=0
until ssh -o ConnectTimeout=3 -o BatchMode=yes $D true 2>/dev/null; do
	i=$((i+1)); [ $i -gt 60 ] && { echo "device ssh not up after ~3 min"; exit 1; }
	sleep 2
done
echo "device ssh up (uptime $(ssh $D cut -d. -f1 /proc/uptime) s)"
# Image with Wi-Fi built in (modules in /lib/modules, `wifi up` at boot from
# /etc/wifi/auto): do not load anything, just watch what boot does.
if ssh $D 'test -f /lib/modules/$(uname -r)/kernel/drivers/net/wireless/broadcom/brcm80211/brcmfmac/brcmfmac.ko'; then
	echo "image has Wi-Fi at boot: observing (no insmod)"
	ssh $D "mkdir -p /tmp/wt; cat > /tmp/wt/watch.sh" <<'EOW'
#!/bin/sh
i=0
until iw dev wlan0 link 2>/dev/null | grep -q '^Connected' && ip -4 addr show wlan0 | grep -q inet || [ $i -ge 120 ]; do i=$((i+1)); sleep 1; done
echo "uptime $(cut -d. -f1 /proc/uptime) s; brcmfmac loaded: $([ -d /sys/module/brcmfmac ] && echo yes || echo no); wcc: $([ -d /sys/module/brcmfmac_wcc ] && echo yes || echo no)"
echo "options: feature_disable=$(cat /sys/module/brcmfmac/parameters/feature_disable 2>/dev/null)"
DTMACF=$(find /proc/device-tree/ -path "*mmc@0/wifi@1/local-mac-address" 2>/dev/null | head -1)
DTMAC=
[ -n "$DTMACF" ] && DTMAC=$(od -An -tx1 "$DTMACF" < /dev/null | tr -s ' \n' ':' | sed 's/^://; s/:$//')
if [ -z "$DTMAC" ]; then
	echo "mac: no local-mac-address in this device tree"
elif [ "$DTMAC" = "$(cat /sys/class/net/wlan0/address 2>/dev/null)" ]; then
	echo "mac: wlan0 uses the device-tree address"
else
	echo "mac: wlan0 does NOT match the device tree"
fi
if iw dev wlan0 link 2>/dev/null | grep -q '^Connected'; then
	echo "connected ($(iw dev wlan0 link | sed -n 's/^.*freq: //p') MHz), address: $(ip -4 addr show wlan0 | grep -c inet) ipv4"
	GW=$(ip route | sed -n 's/^default via \([0-9.]*\) dev wlan0.*/\1/p' | head -1)
	ping -c 10 -i 0.3 -W 3 -I wlan0 "$GW" > /tmp/wt/ping.txt 2>&1
	echo "gateway ping: $(grep -m1 'packets transmitted' /tmp/wt/ping.txt)"
else
	echo "NOT connected after ~120 s"
fi
echo "boot wifi log:"; sed 's/"[^"]*"/".."/g; s/[0-9]\{1,3\}\.[0-9]\{1,3\}\.[0-9]\{1,3\}\.[0-9]\{1,3\}/x.x.x.x/g' /tmp/wifi.log 2>/dev/null | head -6
echo "F2 header checksum errors: $(dmesg | grep -c 'HW header checksum error')"
dmesg | grep -E 'sdhci-s5l8940x|lpo|brcmf_(attach|sdio_firmware|c_preinit)|Firmware:|k93w (firmware|enable|fwcon)|corrupt' | cut -c1-150 | head -12
EOW
	OUT=~/wifi-boot-$(date +%m%d-%H%M).txt
	ssh $D 'sh /tmp/wt/watch.sh' > $OUT 2>&1
	echo "---- summary ----"; cat $OUT
	{ echo "---- dmesg ----"; ssh $D 'dmesg'; } >> $OUT
	echo "saved $OUT"
	exit 0
fi
if ssh $D 'test -e /tmp/wt/started'; then
	echo "test already started this boot -- fetching its result"
else
	ssh $D 'mkdir -p /tmp/fw/brcm /tmp/mod /tmp/wt'
	for f in brcmutil brcmfmac brcmfmac-wcc; do ssh $D "cat > /tmp/mod/$f.ko" < ~/$f.ko; done
	for f in bin txt; do ssh $D "cat > /tmp/fw/brcm/brcmfmac4329-sdio.$f" < ~/fw-k93-brcm/brcmfmac4329-sdio.$f; done
	ssh $D "grep -q ^macaddr= /tmp/fw/brcm/brcmfmac4329-sdio.txt || echo macaddr=$MAC >> /tmp/fw/brcm/brcmfmac4329-sdio.txt"
	if [ -r "$WIFICONF" ]; then
		ssh $D 'umask 077; cat > /tmp/wpa.conf' < "$WIFICONF"
		echo "wifi config copied to the device"
	else
		ssh $D 'rm -f /tmp/wpa.conf'
		echo "no $WIFICONF: scan only, no connect"
	fi
	ssh $D "cat > /tmp/wt/run.sh" <<EOT
#!/bin/sh
echo mb=$MB pd=$PD > /tmp/wt/started
cat /proc/uptime > /tmp/wt/t0
echo -n /tmp/fw > /sys/module/firmware_class/parameters/path
echo $MB > /sys/module/sdhci_s5l8940x/parameters/max_blk
echo $PD > /sys/module/sdhci_s5l8940x/parameters/pio_delay
insmod /tmp/mod/brcmutil.ko
insmod /tmp/mod/brcmfmac.ko feature_disable=8192
insmod /tmp/mod/brcmfmac-wcc.ko
i=0
until [ -e /sys/class/net/wlan0 ] || [ \$i -ge 20 ]; do i=\$((i+1)); sleep 1; done
if [ -e /sys/class/net/wlan0 ]; then
	echo "wlan0 after ~\$i s"
	ifconfig wlan0 up && echo "wlan0 up"
	sleep 4
	iw dev wlan0 scan > /tmp/wt/scan.txt 2>&1; echo "scan rc \$?"
	echo "scan: \$(grep -c '^BSS' /tmp/wt/scan.txt) BSS, \$(grep -c 'freq: 5' /tmp/wt/scan.txt) on 5 GHz"
	if [ -s /tmp/wpa.conf ]; then
		setsid wpa_supplicant -D nl80211 -i wlan0 -c /tmp/wpa.conf > /tmp/wt/wpa.log 2>&1 < /dev/null &
		i=0
		until grep -q CTRL-EVENT-CONNECTED /tmp/wt/wpa.log || [ \$i -ge 45 ]; do i=\$((i+1)); sleep 1; done
		if grep -q CTRL-EVENT-CONNECTED /tmp/wt/wpa.log; then
			echo "connected after ~\$i s (\$(iw dev wlan0 link | sed -n 's/^.*freq: //p') MHz)"
			grep -o 'PTK=[A-Z0-9]* GTK=[A-Z0-9]*' /tmp/wt/wpa.log | head -1
			if udhcpc -i wlan0 -n -q -t 8 > /tmp/wt/dhcp.log 2>&1; then
				echo "dhcp ok"
				GW=\$(ip route | sed -n 's/^default via \([0-9.]*\) dev wlan0.*/\1/p' | head -1)
				if [ -n "\$GW" ]; then
					ping -c 10 -i 0.3 -W 3 -I wlan0 "\$GW" > /tmp/wt/ping.txt 2>&1
					echo "gateway ping: \$(grep -m1 'packets transmitted' /tmp/wt/ping.txt)"
					echo "gateway rtt: \$(grep -m1 '^round-trip' /tmp/wt/ping.txt | sed 's/^round-trip //')"
				else
					echo "no default route via wlan0"
				fi
			else
				echo "dhcp FAILED"
			fi
		else
			echo "NOT connected after 45 s"
			grep -E 'CTRL-EVENT-(DISCONNECTED|ASSOC-REJECT|SSID-TEMP-DISABLED)|Handshake failed' /tmp/wt/wpa.log \
				| sed -E 's/([0-9a-f]{2}:){5}[0-9a-f]{2}/xx/g; s/ssid="[^"]*"/ssid=.../g' | head -4
		fi
	fi
	echo "F2 header checksum errors: \$(dmesg | grep -c 'HW header checksum error')"
else
	echo "no wlan0 after 20 s"
fi
sleep 2
ifconfig -a > /tmp/wt/ifconfig.txt 2>&1
dmesg > /tmp/wt/dmesg.txt
touch /tmp/wt/done
EOT
	ssh $D 'chmod +x /tmp/wt/run.sh; setsid nohup /tmp/wt/run.sh > /tmp/wt/run.log 2>&1 < /dev/null &'
	echo "started on the device (mb=$MB pd=$PD); waiting up to ~2 min"
fi
i=0
until ssh $D 'test -e /tmp/wt/done'; do
	i=$((i+1)); [ $i -gt 50 ] && { echo "not done yet; run me again later"; exit 1; }
	sleep 3
done
OUT=~/wifi-test2-$(ssh $D 'cat /tmp/wt/started | tr " =" "_-"')-$(date +%m%d-%H%M).txt
ssh $D 'cat /tmp/wt/started /tmp/wt/run.log /tmp/wt/dmesg.txt' > $OUT
echo "saved $OUT"
echo "---- summary ----"
ssh $D 'cat /tmp/wt/run.log'
echo "---- driver ----"
grep -E "k93w (firmware|enable|fwcon)|corrupt|brcmf_attach|Firmware:" $OUT | head -10

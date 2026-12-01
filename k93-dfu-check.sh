#!/bin/bash
# ~/k93-dfu-check.sh -- what state is the iPad in, as raphael sees it on USB?
#   ~/k93-dfu-check.sh           one line, now
#   ~/k93-dfu-check.sh --watch   keep watching; print a line on every change
# States: not connected | normal (iOS or Linux) | recovery |
#         DFU (clean, not pwned) | DFU PWNED (checkm8) -- ready for
#         ~/boot-k93-pico.sh | DFU, garbled (a checkm8 attempt broke it:
#         force-restart into DFU and try again) | Linux is running
# The USB serial string carries the state (a pwned device adds
# PWND:[checkm8]); ECID and serial number are never printed. 2026-11-30.
state() {
	local ids serial
	ids=$(lsusb | grep -o -i -E "05ac:(1227|1281|129f|12a[0-9a-f])" | head -n 1)
	if [ -z "$ids" ] && lsusb | grep -q -i "0525:a4aa"; then
		# the k93's Linux USB gadget (CDC Ethernet + ACM): Linux is up
		echo "Linux is running (USB gadget 0525:a4aa) -- ssh root@10.55.0.2"; return
	fi
	case "${ids,,}" in
		"") echo "not connected (no Apple device on raphael's USB)"; return ;;
		05ac:1281) echo "recovery mode (iBoot/iBEC) -- not DFU"; return ;;
		05ac:1227) ;;
		*) echo "normal mode ($ids): iOS or Linux is running -- not DFU"; return ;;
	esac
	serial=$(sudo lsusb -v -d 05ac:1227 2>/dev/null | sed -n 's/^ *iSerial *[0-9]* //p')
	if printf '%s' "$serial" | grep -q "PWND:"; then
		echo "DFU PWNED ($(printf '%s' "$serial" | grep -o 'PWND:\[[^]]*\]')) -- ready: run ~/boot-k93-pico.sh"
	elif printf '%s' "$serial" | grep -q "CPID:"; then
		echo "DFU (clean, not pwned) -- CPID $(printf '%s' "$serial" | grep -o 'CPID:[0-9a-fA-F]*' | cut -d: -f2): now to the Pico"
	else
		echo "DFU, but garbled (serial '${serial:-none}') -- a checkm8 attempt broke it: force-restart into DFU and try again"
	fi
}
if [ "${1:-}" = --watch ]; then
	last=
	while :; do
		s=$(state)
		[ "$s" != "$last" ] && echo "$(date +%T)  $s"
		last=$s
		sleep 1
	done
else
	state
fi

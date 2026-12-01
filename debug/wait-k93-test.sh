#!/bin/sh
# wait-k93-test.sh [max_seconds]
# Wait for the next wifi-test2 result file that is newer than "now", then
# print its summary.  Waits on the file itself -- no pgrep/pkill, which
# match their own command line when run over ssh.
MAX=${1:-600}
mark=$(mktemp)
t=0
while [ $t -lt "$MAX" ]; do
	f=$(find "$HOME" -maxdepth 1 -name 'wifi-test2-mb-*.txt' -newer "$mark" 2>/dev/null | head -1)
	if [ -n "$f" ]; then
		sleep 2	# let the summary finish writing
		rm -f "$mark"
		echo "== $f"
		grep -v '^\[' "$f" | head -20
		echo "frame errors: $(grep -c 'HW header checksum error' "$f")"
		exit 0
	fi
	sleep 5; t=$((t + 5))
done
rm -f "$mark"
echo "no new result after $MAX s"
exit 1

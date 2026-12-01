#!/bin/sh
# stub sxmo_dmenu.sh for tests: logs each menu (args + items) to
# /tmp/stub.log and answers menu N with the first item containing $PICK_N
# (exit 1, like a dismissed menu, when PICK_N is unset).
case "$1" in isopen) exit 1 ;; close) exit 0 ;; esac
n=$(cat /tmp/stub.n 2>/dev/null || echo 0); n=$((n + 1)); echo "$n" > /tmp/stub.n
items=$(cat)
{ echo "== menu $n: $*"; printf '%s\n' "$items" | sed 's/^/   /'; } >> /tmp/stub.log
eval "pick=\${PICK_$n:-}"
[ -n "$pick" ] || exit 1
printf '%s\n' "$items" | grep -m1 -F -- "$pick" || exit 1

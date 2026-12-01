#!/bin/bash
# ~/boot-k93-pico.sh -- boot Linux on the k93 (iPad2,1, S5L8940X) from pwned
# DFU, with no iOS involved: checkm8 is done by a Raspberry Pi Pico running
# checkm8-a5's 8940.uf2 (~/pico-checkm8/8940.uf2, from Legacy iOS Kit's
# checkm8-pico.zip). The other route, ~/boot-k93.sh, reaches DFU from a
# jailbroken iOS (kDFU). 2026-11-30.
#
# Before running this:
#   1. The Pico (8940.uf2 flashed) on the iPad's cable, the iPad in DFU mode:
#      hold Power + Home 10 s, let go of Power, keep Home 10 s more. The
#      Pico's LED says when checkm8 has worked.
#   2. Move the iPad's cable from the Pico to raphael.
# Then:  ~/boot-k93-pico.sh
#
# What it sends: our iBSS.k93.patched with primepwn, then cascadia's flash.sh
# --skip-pwn with the ENCRYPTED iBEC -- right after checkm8 the AES GID key
# is still there (kDFU is the route that needs the plain one), then the
# staged bundle + loader (output/staging-*.bin).
set -euo pipefail
LIK=~/Legacy-iOS-Kit
LBIN=$LIK/bin/linux/x86_64
FW=~/cascadia/build/firmware-k93
IBSS=$FW/iBSS.k93.patched
IBEC=$FW/iBEC.k93.patched.autogo.dfu

fail() { echo "error: $*" >&2; exit 1; }
for f in "$IBSS" "$IBEC" "$LBIN/primepwn" "$LBIN/irecovery"; do
	[ -e "$f" ] || fail "missing $f"
done

echo "==> the device:"
info=$(sudo "$LBIN/irecovery" -q 2>&1 || true)
printf '%s\n' "$info" | grep -E "^(CPID|MODE|PWND|NAME|PRODUCT|SRTG):" || true
printf '%s\n' "$info" | grep -q "MODE: DFU" \
	|| fail "no device in DFU mode on raphael (did the cable move from the Pico to raphael?)"
printf '%s\n' "$info" | grep -q -i "CPID: 0x8940" \
	|| fail "this is not an S5L8940X (k93) -- not sending k93 images"
printf '%s\n' "$info" | grep -q "PWND" \
	|| fail "DFU, but not pwned: let the Pico run checkm8 first (its LED), then move the cable"

echo "==> iBSS (primepwn): $IBSS"
sudo "$LBIN/primepwn" "$IBSS"
sleep 1
echo "==> iBEC, bundle, loader (cascadia flash.sh --skip-pwn)"
cd ~/cascadia/repo && bash tools/flash.sh --skip-pwn --ibec "$IBEC"

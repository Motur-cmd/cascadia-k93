#!/bin/bash
# Build the k93 (iPad2,1) boot chain out of the user's own 8.4.1 IPSW.
#
# The k93 counterpart of upstream scripts/build-firmware.sh, which is pinned to
# iPad2,5. Produces:
#
#   iBSS.k93.patched              signature patch only
#   iBEC.k93.patched.autogo.dfu         encrypted img3  -- the checkm8 route
#   iBEC.k93.patched.autogo.plain.dfu   plain img3      -- the kDFU route
#
# Why two iBEC packings: after iOS has booted, the AES GID key is gone, so an
# image with a stock-layout KBAG decrypts to nothing and iBSS jumps into
# garbage -- while irecovery reports a clean 100% upload and the device just
# looks switched off. kDFU therefore needs the plain one.
#
# Upstream's verify-ibss-clean.py is NOT run here: its checks are addresses in
# p105's iBSS (Core Reset @0x83ce and that image's cave markers) and mean
# nothing in k93's. Re-deriving it for k93 is open work.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$ROOT/repo"
# Upstream moved every device into devices/<soc>/, but not every checkout has
# been moved: workhorse's tree is still FLAT (scripts/ at the top) while
# shredder's has devices/a5/.  Detect, exactly as bundle-k93.sh does, rather
# than hardcoding one and failing on the other host.
A5="$REPO/devices/a5"
[ -d "$A5/scripts" ] || A5="$REPO"
OUT="$ROOT/build/firmware-k93"
PY="$ROOT/venv/bin/python"
PATCHER="${PATCHER:-$ROOT/iBoot32Patcher}"
IPSW="${IPSW:-$ROOT/ipsw/iPad2,1_8.4.1_12H321_Restore.ipsw}"
BOOTARGS="${BOOTARGS:-cs_enforcement_disable=1 debug=0x14}"

# iPad2,1 / 8.4.1 / 12H321 "Donner", published on The Apple Wiki.
IBSS_IV="781b9672a86ba1b41f8b7fa0af714c94"
IBSS_KEY="bbd7bf676dbcc6ba93c76d496b7af39ae7772eaaad2ec9fb71dc1fd004827784"
IBEC_IV="83220a369c9525f3febb3edd331c65fb"
IBEC_KEY="179027ef30b5008882d6dbd723ceb50c39cba40bb33ba620b71bcbc53ff2d424"

fail() { echo "ERROR: $*" >&2; exit 1; }

[ -x "$PATCHER" ] || fail "no iBoot32Patcher at $PATCHER"
[ -f "$IPSW" ] || fail "no IPSW at $IPSW"
mkdir -p "$OUT"

build_one() {
    local name="$1" iv="$2" key="$3"
    echo "==> $name: extract, decrypt, patch"
    unzip -o -j "$IPSW" "Firmware/dfu/${name}.k93.RELEASE.dfu" -d "$OUT" >/dev/null \
        || fail "$name not in $IPSW -- is this an iPad2,1 8.4.1 IPSW?"
    "$PY" "$A5/scripts/img3decrypt.py" \
        "$OUT/${name}.k93.RELEASE.dfu" "$OUT/${name}.dec" "$iv" "$key" >/dev/null
    "$PATCHER" "$OUT/${name}.dec" "$OUT/${name}.patched" -b "$BOOTARGS" >/dev/null \
        || fail "iBoot32Patcher failed on $name"
    echo "    $(stat -c%s "$OUT/${name}.patched") bytes patched"
}

build_one iBSS "$IBSS_IV" "$IBSS_KEY"
build_one iBEC "$IBEC_IV" "$IBEC_KEY"

echo "==> iBEC: auto-go hook (k93 constants)"
"$PY" "$ROOT/k93-fixed.py" "$OUT/iBEC.patched" "$OUT/iBEC.autogo"

echo "==> iBEC: repack encrypted img3 (checkm8 route)"
"$PY" "$A5/scripts/img3encrypt.py" \
    "$OUT/iBEC.k93.RELEASE.dfu" "$OUT/iBEC.autogo" \
    "$OUT/iBEC.k93.patched.autogo.dfu" "$IBEC_IV" "$IBEC_KEY" >/dev/null

echo "==> iBEC: repack plain img3 (kDFU route)"
"$PY" "$A5/scripts/img3pack.py" \
    "$OUT/iBEC.k93.RELEASE.dfu" "$OUT/iBEC.autogo" \
    "$OUT/iBEC.k93.patched.autogo.plain.dfu" >/dev/null

cp "$OUT/iBSS.patched" "$OUT/iBSS.k93.patched"

echo
echo "built in $OUT:"
for f in iBSS.k93.patched iBEC.k93.patched.autogo.dfu iBEC.k93.patched.autogo.plain.dfu; do
    printf '  %-38s %8s bytes  %s\n' "$f" "$(stat -c%s "$OUT/$f")" \
        "$(sha256sum "$OUT/$f" | cut -c1-16)"
done

#!/bin/bash
# Assemble the k93 staging bundle natively.
#
# Upstream does this inside ./cascadia build, which needs Docker and hardcodes
# dtb/p105ap.dtb in five places. build-bundle.sh itself has no Docker in it, so
# the only thing actually missing is a k93 path to it.
#
#   [linux_boot loader][pad to 0x8000][zImage-dtb]   loaded at 0x80000000
#
# RESOLVED 2026-11-17, on hardware.  This used to warn that pongo/linux_boot.c
# paints at p105's hardcoded "FB 0x9F6FC000 (768x1024)" while k93's real
# scanout address was unknown -- iBoot fills vram/pram at runtime and both are
# zero in the static ADT on BOTH boards, so upstream got theirs by observation.
#
# Observed the same way here, and the address MATCHES.  Writing straight to
# /dev/fb0 reaches the panel.  Method, if it ever needs redoing:
#
#   dd if=/dev/zero    of=/dev/fb0 bs=1M count=3       # clear
#   dd if=/dev/urandom of=/dev/fb0 bs=4096 count=192   # first 192 rows
#
# 192 rows x 4096 bytes = 196608 pixels, and they appear as a 192x1024 stripe
# -- pixel-exact, nothing lost, NO skew.  A wrong stride would have produced a
# diagonal staircase instead.  So 1024x768 at stride 4096 is right.
#
# What IS wrong is orientation.  Buffer row 0..767 maps left-to-right across
# the panel, and pixel 0..1023 within a row maps BOTTOM-TO-TOP, so the image's
# top edge lies along the panel's left edge: rotated 90 degrees CCW with Home
# at the bottom.  Determinant of that mapping is +1, so it is a clean rotation
# with no mirroring.  Upright view is Home on the LEFT; the software fix is a
# console/X rotation (try fbcon=rotate:1), NOT a geometry or address change.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$ROOT/repo"
# Upstream moved every device into devices/<soc>/ (merged 2026-11-05, a8b3116).
# A5 is ours; everything below hangs off that rather than the repo root.
#
# Not every tree has been moved, though, and that matters: splinter's
# ~/cascadia/repo is still FLAT (build/linux, dtb/, output/ at the top), while
# shredder's has devices/a5/.  Copying this script between them with the path
# hardcoded fails with "no zImage -- run the kernel build first" even though
# the kernel is sitting right there freshly built, which is a thoroughly
# misleading way to say "wrong layout".  Detect instead.
A5="$REPO/devices/a5"
[ -d "$A5/build/linux" ] || [ -d "$A5/dtb" ] || A5="$REPO"
DTB="${DTB:-$A5/dtb/k93ap.dtb}"
ZIMAGE="$A5/build/linux/arch/arm/boot/zImage"
OUT="$A5/output"

fail() { echo "ERROR: $*" >&2; exit 1; }

[ -f "$ZIMAGE" ] || fail "no zImage -- run the kernel build first"
[ -f "$DTB" ] || fail "no dtb at $DTB"
mkdir -p "$OUT"

echo "==> appending dtb to zImage"
cat "$ZIMAGE" "$DTB" > "$OUT/zImage-dtb"
want=$(( $(stat -c%s "$ZIMAGE") + $(stat -c%s "$DTB") ))
got=$(stat -c%s "$OUT/zImage-dtb")
[ "$want" = "$got" ] || fail "zImage-dtb is $got bytes, expected $want"
echo "    zImage $(stat -c%s "$ZIMAGE") + dtb $(stat -c%s "$DTB") = $got"

echo "==> building staging bundle"
( cd "$A5" && bash build-bundle.sh 2>&1 | tail -6 )

[ -s "$OUT/staging-bundle.bin" ] || fail "no staging-bundle.bin produced"

echo
echo "built:"
for f in zImage-dtb staging-bundle.bin linux-boot.bin; do
    [ -f "$OUT/$f" ] || continue
    printf '  %-22s %9s bytes  %s\n' "$f" "$(stat -c%s "$OUT/$f")" \
        "$(sha256sum "$OUT/$f" | cut -c1-16)"
done
echo
echo "NOTE: 0x9F6FC000 is CORRECT on k93 -- confirmed on hardware 2026-11-17."
echo "      The scanout matches p105's address and is NOT skewed: a 1024x768"
echo "      stride-4096 buffer maps onto the panel pixel-exactly."
echo "      It is ROTATED 90 degrees CCW though -- with Home at the bottom the"
echo "      image's top edge runs down the panel's LEFT edge, so the loader's"
echo "      status text reads sideways.  Upright view: Home on the LEFT."

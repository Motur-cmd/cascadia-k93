#!/bin/bash
# Pull k93's Wi-Fi, Bluetooth and touch firmware out of the user's own IPSW.
#
# The k93 counterpart of the rootfs half of upstream's build-firmware.sh, which
# is pinned to p105's BCM4334 ("Borg") paths. None of these files ship with the
# repository: they are Apple's, and they come out of the IPSW the user already
# supplies.
#
# How the paths were found: upstream's rootfs-extract.py can only fetch a path
# you already know, so rootfs-ls.py (ours) walks the HFS+ catalog and
# reconstructs every full path. For k93 that gives wifi/4329c0/, where p105 has
# wifi/4334b1/. Apple names the module in both the Wi-Fi path and the Bluetooth
# patchram: p105's is "Borg", k93's is "Second" -- hence second.bin/second.txt
# and "BCM43291A0 ... Second Module".
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$ROOT/repo"
PY="$ROOT/venv/bin/python"
OUT="$ROOT/fw-k93"
IPSW="${IPSW:-$ROOT/ipsw/iPad2,1_8.4.1_12H321_Restore.ipsw}"

# iPad2,1 / 8.4.1 / 12H321 "Donner". Published on The Apple Wiki.
DMG="058-24482-024.dmg"
ROOTFS_KEY="d33bfc10cc397ae008d2e56685acb172b74f0eccbe652ecd52e234ab12705980b6483b60"

# "BCM43291A0 37.4 MHz Class 1.5 Olympic Second Module" -- the tail of the name.
BT_MODULE="Second Module"

fail() { echo "ERROR: $*" >&2; exit 1; }
[ -f "$IPSW" ] || fail "no IPSW at $IPSW"
mkdir -p "$OUT"

echo "==> Wi-Fi, touch and BlueTool out of the root filesystem"
"$PY" "$REPO/scripts/rootfs-extract.py" "$IPSW" "$DMG" "$ROOTFS_KEY" \
    /usr/share/firmware/wifi/4329c0/second.bin "$OUT/bcm4329c0-second.bin" \
    /usr/share/firmware/wifi/4329c0/second.txt "$OUT/bcm4329c0-nvram.txt" \
    /usr/share/firmware/multitouch/K93.mtprops "$OUT/K93.mtprops" \
    /usr/sbin/BlueTool "$OUT/BlueTool"

echo "==> Bluetooth patchram out of BlueTool"
"$PY" "$REPO/scripts/extract-bt-firmware.py" "$OUT/BlueTool" "$BT_MODULE" \
    "$OUT/BCM43291A0.hcd"
rm -f "$OUT/BlueTool"

# Refuse anything that is not the firmware we verified, the way upstream's
# extractors do -- a wrong file here fails at runtime, on the device, silently.
echo "==> checking"
grep -aq "4329c0/sdio-ag-cdc" "$OUT/bcm4329c0-second.bin" \
    || fail "bcm4329c0-second.bin is not the 4329c0 SDIO firmware"
grep -aq "^vendid=0x14e4" "$OUT/bcm4329c0-nvram.txt" \
    || fail "bcm4329c0-nvram.txt is not a Broadcom NVRAM"
echo "    ok: $(strings "$OUT/bcm4329c0-second.bin" | grep -m1 'Version: ')"

echo "==> installing into the initramfs"
T="$REPO/build/initramfs-root"
mkdir -p "$T/lib/firmware/brcm"
# brcmfmac asks for brcm/brcmfmac4329-sdio.bin and the matching .txt NVRAM.
cp "$OUT/bcm4329c0-second.bin" "$T/lib/firmware/brcm/brcmfmac4329-sdio.bin"
cp "$OUT/bcm4329c0-nvram.txt"  "$T/lib/firmware/brcm/brcmfmac4329-sdio.txt"
# btbcm names the patchram from the subversion it reads over HCI. Linux 6.12
# knows only { 0x4217, "BCM4329B1" } (002.002.023); ours is a 43291A0 at
# 003.001.013, which would encode as 0x610d and is NOT in that table. So this
# filename is provisional -- see K93-PORT-NOTES.md.
cp "$OUT/BCM43291A0.hcd" "$T/lib/firmware/brcm/"
cp "$OUT/K93.mtprops" "$T/lib/firmware/"

echo
echo "installed:"
for f in brcm/brcmfmac4329-sdio.bin brcm/brcmfmac4329-sdio.txt \
         brcm/BCM43291A0.hcd K93.mtprops; do
    printf '  %-32s %8s bytes\n' "$f" "$(stat -c%s "$T/lib/firmware/$f")"
done
echo
echo "Rebuild the kernel to embed them: BOARD=k93ap bash scripts/build-kernel.sh"

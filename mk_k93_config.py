#!/usr/bin/env python3
"""Derive config/k93ap.config from upstream's config/p105ap.config.

Same asserted-substitution approach as mk_k93_dts.py: every change must match
or this fails loudly rather than silently producing a p105 config under a k93
name.

The substantive change is the SDIO stack. p105 carries its BCM4334 on USB/HSIC
and therefore trims the whole MMC subsystem out ("No SD/MMC"); k93 carries a
BCM4329 on SDIO, so MMC/SDIO must be in and the USB brcmfmac path is dead
weight. Note the host controller driver does not exist yet (the SD host is
behind the IOP), so this enables the subsystem the eventual driver needs --
it does not by itself produce working Wi-Fi.
"""
import sys

SRC = sys.argv[1] if len(sys.argv) > 1 else "config/p105ap.config"
DST = sys.argv[2] if len(sys.argv) > 2 else "config/k93ap.config"

SUBS = [
    # brcmfmac: SDIO instead of USB/HSIC.
    (
        "CONFIG_BRCMFMAC_USB=y",
        "# k93 carries its BCM4329 on SDIO, not USB/HSIC like p105's BCM4334.\n"
        "# CONFIG_BRCMFMAC_USB is not set\n"
        "CONFIG_BRCMFMAC_SDIO=y",
    ),
    # The MMC trim is a p105 fact and is actively wrong here.
    (
        "# No SD/MMC, no SATA/SCSI, no optical.",
        "# No SATA/SCSI, no optical.  SD/MMC IS needed on k93: the Wi-Fi is SDIO.",
    ),
    (
        "# CONFIG_MMC is not set",
        "# SDIO stack for the BCM4329. The s5l8940x SD host controller driver\n"
        "# does NOT exist yet (the host sits behind the IOP coprocessor), so\n"
        "# this enables the subsystem that driver will plug into -- on its own\n"
        "# it does not give working Wi-Fi.\n"
        "CONFIG_MMC=y\n"
        "CONFIG_MMC_BLOCK=y\n"
        "CONFIG_PWRSEQ_SIMPLE=y",
    ),
]

HEADER_OLD = "# P105AP"
HEADER_NEW = "# K93AP"


def main():
    text = open(SRC, encoding="utf-8").read()
    for old, new in SUBS:
        if old not in text:
            raise SystemExit("config substitution target missing: %r" % old[:60])
        text = text.replace(old, new, 1)
    # Cosmetic, and only if upstream's header is where we think it is.
    text = text.replace(HEADER_OLD, HEADER_NEW)
    open(DST, "w", encoding="utf-8").write(text)
    print("wrote %s (%d substitutions)" % (DST, len(SUBS)))


if __name__ == "__main__":
    main()

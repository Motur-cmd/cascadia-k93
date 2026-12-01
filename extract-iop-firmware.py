#!/usr/bin/env python3
"""extract-iop-firmware.py -- the IOP firmware, out of the user's own IPSW.

    extract-iop-firmware.py <ipsw> <out.bin> [<kernelcache.out>]

The S5L8940X has an I/O coprocessor ("IOP", Apple's "slave processor") that
owns both the NAND controller and the SDIO host. iOS does not program the SD
host from the ARM core at all: com.apple.driver.AppleIOPSDIO posts messages to
an endpoint, and the register work happens inside the IOP's own firmware.

That firmware is Apple's, so this repository does not carry it -- exactly like
the SGX microkernel, it comes out of the IPSW the user already has. This is the
IOP counterpart of upstream's scripts/extract-sgx-firmware.py.

What it is: 147456 bytes of raw 32-bit ARM, an exception vector table at
offset 0 (b 0x40, then seven ldr pc,[pc,#0x18]), built from the same
iBoot-2261.30.37 tree as the rest of the firmware. It carries its own banner,
"EmbeddedIOP for s5l8940xiop, Copyright 2007-2014, Apple Inc.", and contains
both function modules -- function_fmi (NAND) and the iopsdio_* routines
(iopsdio_transferSDIOData, iopsdio_read_packet...) that do the SDIO work.

Pipeline: IPSW -> kernelcache.release.k93 -> IMG3 decrypt -> XNU LZSS ->
prelinked kext com.apple.driver.IOP_s5l8940xiop_firmware -> its
__DATA,fwFirmwareImage section.
"""
import hashlib
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent

# iPad2,1 / 8.4.1 / 12H321 ("Donner"). Published on The Apple Wiki; these are
# decryption keys for firmware the user already owns, not firmware itself.
KC_NAME = "kernelcache.release.k93"
KC_IV = "38d12734c845d1dcdb84846caf619da7"
KC_KEY = "6dea51edc4c6f6c205e25ca1d9af5b9ee7167ed5685a937ad892e7fcbfb3e615"

KEXT = "com.apple.driver.IOP_s5l8940xiop_firmware"
SECTION = "fwFirmwareImage"

# The driver will use offsets into these exact bytes, so anything else is
# refused rather than half-loaded (same policy as extract-sgx-firmware.py).
EXPECT_SHA256 = "d860902f8be4d9576f8e30abef0fb3c8eb5922061f8a598bb57af7740892951f"
EXPECT_SIZE = 147456


def run(*args):
    out = subprocess.run([sys.executable, *map(str, args)],
                         capture_output=True, text=True)
    if out.returncode != 0:
        raise SystemExit("%s failed:\n%s" % (args[0], out.stderr.strip()[:500]))
    return out.stdout


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    ipsw, out_path = Path(sys.argv[1]), Path(sys.argv[2])
    keep_kc = Path(sys.argv[3]) if len(sys.argv) > 3 else None

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        with zipfile.ZipFile(ipsw) as z:
            names = [n for n in z.namelist() if n.endswith(KC_NAME)]
            if not names:
                raise SystemExit("%s not in %s -- wrong IPSW?" % (KC_NAME, ipsw))
            (tmp / "kc.img3").write_bytes(z.read(names[0]))

        print("==> decrypt kernelcache")
        run(HERE / "repo/scripts/img3decrypt.py",
            tmp / "kc.img3", tmp / "kc.lzss", KC_IV, KC_KEY)

        print("==> decompress (XNU complzss, adler32 checked)")
        run(HERE / "unlzss.py", tmp / "kc.lzss", tmp / "kc.macho")

        print("==> carve %s" % KEXT)
        run(HERE / "kextract.py", tmp / "kc.macho", KEXT, tmp / "fw.macho")

        print("==> extract __DATA,%s" % SECTION)
        run(HERE / "kextract.py", tmp / "fw.macho", "section", SECTION, out_path)

        if keep_kc:
            keep_kc.write_bytes((tmp / "kc.macho").read_bytes())
            print("==> kept decrypted kernelcache at %s" % keep_kc)

    blob = out_path.read_bytes()
    got = hashlib.sha256(blob).hexdigest()
    print("\nsize   %d (expected %d)" % (len(blob), EXPECT_SIZE))
    print("sha256 %s" % got)
    if len(blob) != EXPECT_SIZE or got != EXPECT_SHA256:
        out_path.unlink(missing_ok=True)
        raise SystemExit("NOT the 12H321 s5l8940xiop firmware -- refusing it")
    if blob[:4] != bytes.fromhex("0e0000ea"):
        raise SystemExit("missing the ARM reset-vector branch at offset 0")
    print("OK: 12H321 EmbeddedIOP s5l8940xiop firmware")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Disassemble a flat ARM image or a Mach-O __text section.

  armdis.py <file> <start_off> <count> [--thumb] [--base 0xADDR] [--skipdata]

--skipdata keeps going past words that do not decode (literal pools inside
__text), printing them as .byte, instead of stopping at the first one.

The IOP firmware is a flat image whose load address we do not yet know, so
--base defaults to 0 and addresses printed are file offsets. Branch targets
are therefore also file offsets, which is what we want while mapping it.
"""
import sys

from capstone import CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, Cs


def main():
    path = sys.argv[1]
    start = int(sys.argv[2], 0)
    count = int(sys.argv[3], 0)
    thumb = "--thumb" in sys.argv
    base = 0
    if "--base" in sys.argv:
        base = int(sys.argv[sys.argv.index("--base") + 1], 0)

    data = open(path, "rb").read()
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    md.detail = False
    if "--skipdata" in sys.argv:
        md.skipdata = True

    shown = 0
    for insn in md.disasm(data[start:start + count * 8] if "--skipdata" not in sys.argv else data[start:start + count * 4], base + start):
        print("%08x  %-8s %s" % (insn.address, insn.mnemonic, insn.op_str))
        shown += 1
        if shown >= count:
            break
    if shown == 0:
        print("(nothing disassembled -- wrong mode?)")


if __name__ == "__main__":
    main()

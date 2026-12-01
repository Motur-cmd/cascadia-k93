#!/usr/bin/env python3
"""Find Thumb-2 MOVW/MOVT pairs that materialise a 32-bit constant.

armv7 clang builds string/global references as movw rN,#lo16 ; movt rN,#hi16
rather than literal pools, so a plain word scan finds no xrefs.

  movscan.py <kext.macho> <0xTARGET> [0xTARGET ...]   # who builds this address
  movscan.py <kext.macho> all                         # every reconstructed const
"""
import struct
import sys

LC_SEGMENT = 0x1


def sections(data):
    _m, _c, _s, _f, ncmds, _sz, _fl = struct.unpack_from("<7I", data, 0)
    out = []
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            _n = data[off + 8:off + 24].rstrip(b"\0").decode()
            _vm, _vs, _fo, _fs, _a, _b, nsects, _c2 = struct.unpack_from("<8I", data, off + 24)
            so = off + 56
            for _i in range(nsects):
                sn = data[so:so + 16].rstrip(b"\0").decode()
                sg = data[so + 16:so + 32].rstrip(b"\0").decode()
                sa, ss, sfo = struct.unpack_from("<3I", data, so + 32)
                out.append((sg, sn, sa, ss, sfo))
                so += 68
        off += cmdsize
    return out


def mov_imm16(hw1, hw2):
    """Decode a Thumb-2 MOVW/MOVT T3 pair of halfwords -> (Rd, imm16)."""
    i = (hw1 >> 10) & 1
    imm4 = hw1 & 0xF
    imm3 = (hw2 >> 12) & 7
    rd = (hw2 >> 8) & 0xF
    imm8 = hw2 & 0xFF
    return rd, (imm4 << 12) | (i << 11) | (imm3 << 8) | imm8


def scan(data, sect):
    """Yield (vmaddr_of_movw, Rd, value) for each MOVW[+MOVT] pair."""
    _sg, _sn, sa, ss, sfo = sect
    blob = data[sfo:sfo + ss]
    n = len(blob)
    pending = {}
    i = 0
    while i + 3 < n:
        hw1, hw2 = struct.unpack_from("<2H", blob, i)
        is_movw = (hw1 & 0xFBF0) == 0xF240
        is_movt = (hw1 & 0xFBF0) == 0xF2C0
        if is_movw:
            rd, imm = mov_imm16(hw1, hw2)
            pending[rd] = (sa + i, imm)
            i += 4
            continue
        if is_movt:
            rd, imm = mov_imm16(hw1, hw2)
            if rd in pending:
                addr, lo = pending.pop(rd)
                yield addr, rd, (imm << 16) | lo
            i += 4
            continue
        # not a mov-imm16; step one halfword
        i += 2


def main():
    data = open(sys.argv[1], "rb").read()
    text = [s for s in sections(data) if s[1] == "__text"][0]
    args = sys.argv[2:]
    if args == ["all"]:
        for addr, rd, val in scan(data, text):
            print("%08x  r%-2d = %08x" % (addr, rd, val))
        return
    targets = {int(a, 0) for a in args}
    for addr, rd, val in scan(data, text):
        if val in targets:
            print("%08x  r%-2d = %08x" % (addr, rd, val))


main()
